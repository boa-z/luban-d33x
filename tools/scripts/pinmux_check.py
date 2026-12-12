#!/usr/bin/env python3
#coding=utf-8
# SPDX-License-Identifier: Apache-2.0
#
# Copyright (C) 2024 ArtInChip Technology Co., Ltd
# Author: ArtInChip
import sys
import os
import re
import glob


def print_error(string):
    print("\t\033[1;31;40m" + string + "\033[0m")


def print_pass(string):
    print("\t\033[1;32;40m" + string + "\033[0m")


def print_warning(string):
    print("\t\033[1;33;40m" + string + "\033[0m")


def is_rtss_pinctrl_node(node_path):
    path_lower = node_path.lower()

    # Check if the node path contains "pinctrl@0" or "pinctrl@00"
    # Example: RTSS: /soc/pinctrl@01700000, Normal: /soc/pinctrl@10700000
    if 'pinctrl@0' in path_lower or 'pinctrl@00' in path_lower:
        return True
    # Check if the node path contains "r_pinctrl"
    if 'r_pinctrl' in path_lower:
        return True
    return False


def decode_pin_name(pinmux_value, node_path):
    port = pinmux_value >> 16
    pin = (pinmux_value >> 8) & 0xff

    is_rtss = is_rtss_pinctrl_node(node_path)

    if is_rtss:
        # RTSS: port range is A~R, so need to adjust port by adding 32
        port_char = chr(ord('R') + port)
        adjusted_port = port + 32
    else:
        # Normal: port range is A~P
        port_char = chr(ord('A') + port)
        adjusted_port = port

    pin_index = (adjusted_port << 8) | pin
    pin_name = f"P{port_char}{pin}"

    return pin_index, pin_name, is_rtss


# ---- SPL display-chain pin muxing pre-reloc check --------------------------
# fdtgrep does not follow phandle references, so the pin groups applied by the
# display chain via pinctrl-0 must carry 'u-boot,dm-pre-reloc' or the SPL logo
# fails. Walk the display graph to find those pin groups and check the mark.
PIPELINE_COMPAT = (
    "artinchip,display-subsystem",
    "artinchip,aic-de",
    "artinchip,aic-rgb",
    "artinchip,aic-lvds",
    "artinchip,aic-dsi",
    "artinchip,aic-tve",
    "aic,rgb-panel",
    "panel-lvds",
)
GRAPH_PROPS = ("ports", "remote-endpoint")
STRUCT_CHILD_PREFIX = ("port", "endpoint", "panel-timing", "display-timings")
MARK_PROPS = ("u-boot,dm-pre-reloc", "u-boot,dm-spl")


def prop_words(prop):
    data = getattr(prop, "data", None)
    if isinstance(data, list) and data and isinstance(data[0], int):
        return data
    return []


def prop_str(prop):
    data = getattr(prop, "data", None)
    if isinstance(data, list) and data and isinstance(data[0], str):
        return data[0]
    return None


def is_gpio_prop(name):
    return name == "gpios" or name.endswith("-gpios")


def find_uboot_config(dtbname):
    d = os.path.dirname(os.path.abspath(dtbname))
    while True:
        hits = glob.glob(os.path.join(d, "build", "uboot*", ".config"))
        if hits:
            return sorted(hits)[0]
        parent = os.path.dirname(d)
        if parent == d:
            break
        d = parent
    return None


def parse_uboot_config(path):
    cfg = {}
    with open(path, "r") as f:
        for line in f:
            m = re.match(r"^(CONFIG_[A-Za-z0-9_]+)=(.*)$", line.strip())
            if m:
                cfg[m.group(1)] = m.group(2).strip().strip('"')
    return cfg


def spl_display_enabled(cfg):
    def on(key):
        return cfg.get(key) == "y"

    falcon = on("CONFIG_SPL_OS_BOOT")
    display = on("CONFIG_AIC_DISP_DE") or on("CONFIG_AIC_DISP_DE_LEGACY")
    spl_dm = on("CONFIG_SPL_DM") and on("CONFIG_SPL_OF_CONTROL")
    return falcon and display and spl_dm


class DisplayPinmuxCollector:

    def __init__(self, tree):
        self.root = tree.root
        self.phandle_map = {}
        self.mux = set()
        self.kept = set()
        self.visited = set()
        self.queue = []

    def node_path(self, node):
        parts = []
        n = node
        while n is not None and n.name != "/":
            parts.append(n.name)
            n = n.parent
        return "/" + "/".join(reversed(parts)) if parts else "/"

    def ancestor_paths(self, node):
        paths = []
        n = node.parent
        while n is not None and n.name != "/":
            paths.append(self.node_path(n))
            n = n.parent
        return paths

    def iter_nodes(self):
        stack = [self.root]
        while stack:
            n = stack.pop()
            yield n
            stack.extend(n.nodes)

    def get_prop(self, node, name):
        try:
            return node.get_property(name)
        except Exception:
            return None

    def is_disabled(self, node):
        s = self.get_prop(node, "status")
        return s is not None and prop_str(s) == "disabled"

    def compat_list(self, node):
        c = self.get_prop(node, "compatible")
        data = getattr(c, "data", None)
        return data if isinstance(data, list) else []

    def is_pipeline(self, node):
        for comp in self.compat_list(node):
            for p in PIPELINE_COMPAT:
                if comp.startswith(p):
                    return True
        return False

    def nearest_pipeline(self, node):
        n = node
        while n is not None and n.name != "/":
            if self.is_pipeline(n):
                return n
            n = n.parent
        return None

    def find_dss(self):
        for n in self.iter_nodes():
            for comp in self.compat_list(n):
                if comp.startswith("artinchip,display-subsystem"):
                    return n
        return None

    def is_marked(self, node):
        for m in MARK_PROPS:
            if self.get_prop(node, m) is not None:
                return True
        return False

    def build_kept(self):
        for n in self.iter_nodes():
            if n.name == "/":
                continue
            if self.is_marked(n):
                self.kept.add(self.node_path(n))
                self.kept.update(self.ancestor_paths(n))

    def resolve(self, cell):
        return self.phandle_map.get(cell)

    def enqueue(self, node):
        if node is not None and id(node) not in self.visited:
            self.queue.append(node)

    def collect_mux(self, node):
        p = self.get_prop(node, "pinctrl-0")
        if p is None:
            return
        for cell in prop_words(p):
            state = self.resolve(cell)
            if state is None or self.is_disabled(state):
                continue
            self.mux.add(self.node_path(state))
            for child in state.nodes:
                if self.get_prop(child, "pinmux") is not None or child.name.startswith("pins"):
                    self.mux.add(self.node_path(child))

    def handle_ref(self, target):
        if target is None or self.is_disabled(target):
            return
        dev = self.nearest_pipeline(target)
        if dev is not None:
            self.enqueue(dev)
        if dev is target:
            return
        for prop in target.props:
            if is_gpio_prop(prop.name) or prop.name in ("backlight", "power-supply"):
                cells = prop_words(prop)
                if cells:
                    self.handle_ref(self.resolve(cells[0]))
            elif prop.name == "pwms":
                cells = prop_words(prop)
                if cells:
                    pwm = self.resolve(cells[0])
                    if pwm is not None and not self.is_disabled(pwm):
                        self.collect_mux(pwm)

    def scan_props(self, node):
        for prop in node.props:
            name = prop.name
            if name in GRAPH_PROPS:
                for cell in prop_words(prop):
                    self.handle_ref(self.resolve(cell))
            elif name in ("backlight", "power-supply") or is_gpio_prop(name):
                cells = prop_words(prop)
                if cells:
                    self.handle_ref(self.resolve(cells[0]))

    def recurse_structural(self, node):
        for child in node.nodes:
            if self.is_disabled(child):
                continue
            if self.is_pipeline(child):
                self.enqueue(child)
                continue
            if child.name.startswith(STRUCT_CHILD_PREFIX):
                self.scan_props(child)
                self.recurse_structural(child)

    def expand(self, device):
        self.visited.add(id(device))
        self.collect_mux(device)
        self.scan_props(device)
        self.recurse_structural(device)

    def run(self):
        for n in self.iter_nodes():
            cells = prop_words(self.get_prop(n, "phandle"))
            if cells:
                self.phandle_map[cells[0]] = n

        dss = self.find_dss()
        if dss is None or self.is_disabled(dss):
            return None

        self.build_kept()
        self.enqueue(dss)
        while self.queue:
            dev = self.queue.pop()
            if id(dev) in self.visited or self.is_disabled(dev):
                continue
            self.expand(dev)
        return self.mux

    def missing(self):
        miss = sorted(path for path in self.mux if path not in self.kept)
        # State containers (e.g. lcd0-0) survive via a marked pin group, so
        # only report the pin groups that actually need the mark.
        return [p for p in miss
                if not any(other.startswith(p + "/") for other in miss)]


def check_spl_display_pinmux(dtbname, verbose=False):
    if not os.path.isfile(dtbname):
        return

    cfgpath = find_uboot_config(dtbname)
    if not cfgpath:
        if verbose:
            print_pass("SPL display pinmux: skipped (no U-Boot .config found)")
        return
    if not spl_display_enabled(parse_uboot_config(cfgpath)):
        if verbose:
            print_pass("SPL display pinmux: skipped (falcon + display driver not both enabled)")
        return

    try:
        import fdt
    except ImportError:
        print_warning("The fdt package is not installed, skip SPL display pinmux check.")
        return

    with open(dtbname, "rb") as f:
        tree = fdt.parse_dtb(f.read())
    collector = DisplayPinmuxCollector(tree)
    if collector.run() is None:
        return

    miss = collector.missing()
    if not miss:
        print_pass("No missing mark in display pinmux")
        return

    print_warning("Missing 'u-boot,dm-pre-reloc' in display pinmux:")
    for path in miss:
        print_warning("\t%s" % path)


def check_pinmux(dtbname):
    if not os.path.isfile(dtbname):
        return

    try:
        import fdt
    except ImportError:
        print_warning("The fdt package is not installed, skip pinmux conflict check.")
        sys.exit()

    pinmux_conflict = False
    # Each node referenced has a phandle value. The value of pinctrl-0
    # indicates which node it refers to. So, we can find the pinmux node uses
    # through pinctrl-0 value. The key of phandle_dict is phandle value,
    # the value of phandle_dict is node path.
    phandle_dict = {}
    # The key of pinmux_dict is pin index, the value of pinmux_dict is the node
    # which use the pin
    pinmux_dict = {}

    # open dtb file and parse it
    with open(dtbname, "rb") as f:
        dtb_data = f.read()
    dt1 = fdt.parse_dtb(dtb_data)

    # Traversing all of the phandle property of DTS, and add it to phandle_dict
    for path, nodes, props in dt1.walk():
        node = dt1.get_node(path)
        phandle = node.get_property("phandle")
        if phandle:
            phandle_dict[phandle.value] = path

    for path, nodes, props in dt1.walk():
        node = dt1.get_node(path)
        pinctrl = node.get_property("pinctrl-0")
        status = node.get_property("status")

        if not status or status.value == "okay":
            # check -gpios pinmux
            for i in range(0, len(props)):
                if props[i].name.find("-gpios") != -1:
                    gpio_node = dt1.get_node(phandle_dict[props[i].data[0]])
                    port = gpio_node.get_property("artinchip,bank-port")
                    pin = props[i].data[1]
                    pin_index = port.value << 8 | pin

                    if pin_index in pinmux_dict:
                        if not pinmux_conflict:
                                pinmux_conflict = True
                        print_error(props[i].name +\
                              " pinmux conflicts with " + \
                              pinmux_dict[pin_index])
                        # if is PN port, then should set port.value to 13
                        if port.value == 6:
                            port.value = 13
                        print_error("\tThe conflicting pin: P"+ \
                                    chr(ord('A') + port.value) + str(pin))
                    else:
                        pinmux_dict[pin_index] = path

            # check pinctrl-0 pinmux
            if pinctrl:
                for i in range(0, len(pinctrl.data)):
                    func_node = dt1.get_node(phandle_dict[pinctrl.data[i]])
                    func_node_path = func_node.path if hasattr(func_node, 'path') else ""

                    pinmux = []

                    for pins in func_node.nodes:
                        if pins.get_property('pinmux') is not None:
                            pinmux += pins.get_property('pinmux')

                    for j in range(0, len(pinmux)):
                        pin_index, pin_name, is_rtss = decode_pin_name(
                            pinmux[j], func_node_path
                        )

                        if pin_index in pinmux_dict:
                            if path == pinmux_dict[pin_index]:
                                continue
                            pinmux_conflict = True
                            print_error(node.name +
                                        " pinmux conflicts with " +
                                        pinmux_dict[pin_index])
                            print_error("\tThe conflicting pin: " + pin_name)

                        else:
                            pinmux_dict[pin_index] = path

    if not pinmux_conflict:
        print_pass("No conflict in pinmux")


if __name__ == "__main__":
    # check dtb file is exist or not
    if not os.path.isfile(sys.argv[1]):
        print_error(sys.argv[1] + " not exist")
        sys.exit()

    check_pinmux(sys.argv[1])
