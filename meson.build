# SPDX-License-Identifier: MPL-2.0
# uvpn-ui: the GUI logic every uvpn app shares, as a static library.
#
# Copyright (C) 2026 OpenVPN Inc.
# Author: Lev Stipakov <lev@lestisoftware.fi>

project('uvpn-ui', 'c',
  version         : '0.1.0',
  license         : 'MPL-2.0',
  meson_version   : '>=1.1',
  default_options : [
    'c_std=c11',
    'warning_level=2',
    'b_ndebug=if-release',
    'default_library=static',
  ])

cc = meson.get_compiler('c')
args = cc.get_argument_syntax() == 'msvc' ? ['-D_CRT_SECURE_NO_WARNINGS'] : []

uvpn_ui_lib = library('uvpn-ui',
  'src/flavour.c', 'src/format.c', 'src/json.c', 'src/managed.c', 'src/model.c',
  'src/status.c', 'src/text.c', 'src/uvpn_ui.c',
  c_args              : args,
  include_directories : include_directories('include'))

# The tests, with the contracts' vectors from the uvpn submodule
test('ui', executable('uvpn-ui-test', 'test/ui_test.c',
  c_args              : args,
  include_directories : include_directories('include', 'src'),
  link_with           : uvpn_ui_lib),
  env : {'UVPN_VECTORS' : meson.project_source_root() / 'subprojects' / 'uvpn' / 'test' / 'vectors'})
