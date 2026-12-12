#!/usr/bin/env python3
# -*- coding:utf-8 -*-
# SPDX-License-Identifier: Apache-2.0
#
# Copyright (C) 2024 ArtInChip Technology Co., Ltd
# Author: ArtInChip
import sys
import os

# The only purpose of this wrapper is to drop the first command line argument
# sys.argv[1], which Buildroot always passes in.
cmd = str(sys.argv[0])
cmd_str = cmd.replace('mk_image_wrapper', 'mk_image')
cmd_str = "python3 " + cmd_str + " " + " ".join(sys.argv[2:])

p = os.system(cmd_str)
