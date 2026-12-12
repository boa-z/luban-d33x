#!/usr/bin/env python3
#coding=utf-8

# SPDX-License-Identifier: Apache-2.0
#
# Copyright (C) 2022, ArtInChip Technology Co., Ltd
# Author: Matteo <duanmt@artinchip.com>

import sys
import os
import argparse

if os.environ.get('LUBAN_PRJ_TOP_DIR'):
    LUBAN_TOPDIR = os.environ['LUBAN_PRJ_TOP_DIR']
else:
    LUBAN_TOPDIR = os.getcwd() + '/'

VERBOSE = False

COLOR_BEGIN = "\033["
COLOR_RED = COLOR_BEGIN + "41;37m"
COLOR_YELLOW = COLOR_BEGIN + "43;30m"
COLOR_WHITE = COLOR_BEGIN + "47;30m"
COLOR_END = "\033[0m"


def pr_err(string):
    print(COLOR_RED + '*** ' + string + COLOR_END)


def pr_info(string):
    print(COLOR_WHITE + '>>> ' + string + COLOR_END)


def pr_conflict(module, defconfig):
    print('\t\033[1;31;40m{:5s} conflicts with {} \033[0m'.format(module, defconfig))


def do_system(cmd):
    if VERBOSE:
        print(f'$ {cmd}')
    return os.system(cmd)


def stage_log(msg):
    global STAGE_CNT

    STAGE_CNT += 1
    if not VERBOSE:
        return

    print('\n--------------------------------------------------------------------------')
    print(str(STAGE_CNT) + '. ' + msg)
    print('--------------------------------------------------------------------------\n')


def parse_luban_board(product, solution):
    with open(os.path.join(LUBAN_TOPDIR, 'target/configs', solution + '_defconfig')) as f:
        for line in f:
            if not line.strip().startswith('LUBAN_BOARD_'):
                continue

            board_macro = line.split('=')[0]
            with open(os.path.join(LUBAN_TOPDIR, 'target', product, 'Config.in')) as f:
                for line in f:
                    if board_macro in line and 'default' in line:
                        return line.split()[1].replace('"', '')

            break

    pr_err(f'Failed to parse board name of {product}')
    sys.exit(1)


def parse_luban_cfg(cfg):
    with open(cfg, 'r') as f:
        line = f.readline()
        solution = line.split('=')[1].strip()

        storage = solution.split('_')[-1]
        if 'nand' not in storage and 'nor' not in storage and 'mmc' not in storage:
            storage = 'mmc'

        product = solution.split('_')[0]
        board = parse_luban_board(product, solution)
        print(f'\tThe current solution: {product} {board} {storage}')
        return solution, product, board, storage


def scan_lite_solution(product, board, storage):
    cfgfiles = []
    board = board.replace('_', '-')
    for defconfig in os.listdir(os.path.join(LITE_TOPDIR, 'target/configs')):
        if defconfig.startswith(product) and board in defconfig:
            cfgfiles.append(defconfig)
            if VERBOSE:
                pr_info('Found solution: ' + defconfig)

    return cfgfiles


def module_is_enable(module, lite_solution):
    keywords = 'AIC_USING_' + module.upper() + '=y'
    with open(os.path.join(LITE_TOPDIR, 'target/configs', lite_solution)) as f:
        if keywords in f.read() and module.upper() != 'WDT':
            return True
        else:
            return False


def get_alias_name(cur, aliass):
    for k in aliass.keys():
        if cur.startswith(k):
            return cur.replace(k, aliass[k])
    return cur


def check_module_conflict(dts_file, lite_solution):
    START_FLAG = ' {'
    END_FLAG = '};'
    conflict_cnt = 0
    excludes = ['rtc', 'cmu']
    aliass = {'spi':'qspi', 'wdt0':'wdt'}

    # open board.dts file and parse it
    with open(dts_file, "r") as f:
        lines = f.readlines()
        found_node = 0
        for line in lines:
            if START_FLAG in line:
                found_node = found_node + 1
                node_name = line.strip().replace('&', '').split()[0]                
                # print(f'  Found module {found_node} \'{node_name}\'')
                continue
            if END_FLAG in line and found_node > 0:
                found_node = found_node - 1
            if found_node > 0 and 'status' in line and 'okay' in line:
                if VERBOSE:
                    print(f'\t{node_name} is enable')
                if node_name in excludes:
                    if VERBOSE:
                        print(f'\t\tIgnore {node_name}')
                    continue

                node_name = get_alias_name(node_name, aliass)
                if VERBOSE:
                    print('\t\tCheck ' + node_name)

                if module_is_enable(node_name, lite_solution):
                    conflict_cnt = conflict_cnt + 1
                    pr_conflict(node_name, lite_solution)

    if not conflict_cnt and VERBOSE:
        pr_info("No module conflict in " + lite_solution)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("-p", "--product", type=str, help="Product name")
    parser.add_argument("-v", "--verbose", action='store_true', help="Verbose log")
    args = parser.parse_args()

    if args.verbose:
        VERBOSE = True

    luban_cfg = LUBAN_TOPDIR + '/output/.current'
    if not os.path.exists(luban_cfg):
        pr_err("Please run in Luban root directory and lunch a solution first")
        sys.exit(1)

    luban_solution, product, board, storage = parse_luban_cfg(luban_cfg)
    if args.product is not None:
        product = args.product

    dts_file = os.path.join(LUBAN_TOPDIR, 'target', product, board, 'board.dts')
    if not os.path.exists(dts_file):
        pr_err(dts_file + " does not exist!")
        sys.exit(1)

    if os.path.exists(os.path.join(LUBAN_TOPDIR, 'luban-lite')):
        LITE_TOPDIR = os.path.join(LUBAN_TOPDIR, 'luban-lite')
    elif os.path.exists(os.path.join(LUBAN_TOPDIR, 'lite')):
        LITE_TOPDIR = os.path.join(LUBAN_TOPDIR, 'lite')
    else:
        if VERBOSE:
            pr_err('\tLuban-Lite SDK not found!')
            pr_info('\tYou should create a symbol link \'luban-lite\' in ' + LUBAN_TOPDIR)
        sys.exit(2)

    if VERBOSE:
        print('Check the resource of ' + product + ' ' + board + ' ' + storage + ' with Luban-Lite')

    STAGE_CNT = 0
    stage_log('Scan the relative solution in Luban-Lite')
    lite_solutions = scan_lite_solution(product, board, storage)

    for s in lite_solutions:
        stage_log('Check the module in ' + s)
        check_module_conflict(dts_file, s)
