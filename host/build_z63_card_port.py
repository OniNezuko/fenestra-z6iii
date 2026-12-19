"""Link the C2.01 Port against the unmodified shared Fenestra Core."""
import re
import json
import struct
import zlib
import os
import sys
from pathlib import Path

from build_card_fenestra import (
    HEADER,
    IMPORTS,
    PIE_MAX_BYTES,
    PORT_ABI,
    PORT_MAGIC,
    PROFILES,
    build_port_iat_source,
    compile_pie_sources,
    link_pie,
    new_output,
    read_core,
    run,
)
from build_card_loader import LOADER, branch, native_inputs
from file_io import sha
from inspect_nvm_guard import inspect_nvm_guard
from platform_profiles import BASE, ROOT, firmware_tag, port_target_tag
from z63_loader_profile import TARGET, load
from z63_ptp_profile import (
    HOOKS as PTP_HOOKS,
    PTP_CAPACITY_ADDRESS,
    PTP_INCOMING_ADDRESS,
    PTP_OPERATIONS_ADDRESS,
    PTP_OPERATIONS_CAPACITY,
    PTP_PAYLOAD_ADDRESS,
    PTP_RESPONSE_ADDRESS,
    PTP_SEND_ADDRESS,
    PTP_SESSION_ADDRESS,
    RUNTIME_WORDS as PTP_RUNTIME_WORDS,
    verify as verify_ptp,
)
from z63_item51_preimages import SITES as ITEM51_SITES
from z63_item51_preimages import assembly_rows as item51_assembly_rows
from z63_item51_preimages import validate as validate_item51
from z63_debug_preimages import (
    RUNTIME_CHECKS as DEBUG_RUNTIME_CHECKS,
    rows as debug_preimage_rows,
    verify as verify_debug_preimages,
)
from z63_raw_precapture_preimages import ENTRY_SITES as PC_ENTRY_SITES
from z63_raw_precapture_preimages import SITES as PC_SITES
from z63_raw_precapture_preimages import assembly_rows as pc_assembly_rows
from z63_raw_precapture_preimages import validate as validate_raw_precapture
from z63_wav_shutter_preimages import SITES as WAV_SITES
from z63_wav_shutter_preimages import ENTRY_SITES as WAV_ENTRY_SITES
from z63_wav_shutter_preimages import SHS_CAVE as WAV_SHS_CAVE
from z63_wav_shutter_preimages import assembly_rows as wav_assembly_rows
from z63_wav_shutter_preimages import validate as validate_wav_shutter
import z63_c6_preimages as c6_preimages_mod
import z63_c24_preimages as c24_preimages_mod


MENU_ROUTES = (
    ('page', 0x403edb18, 52, '00bc14103c5f91003185846a0eaaafa473b32de86fe2948b4707f8b833532204'),
    ('text', 0x40339f30, 108, '366c1a304e32e745c6f2641d084d2c334960f26e895eb9b35d98a02f863af2ce'),
    ('font', 0x40339f9c, 200, '0c1592ce35acd62495eb0db2855bdbc463db8e173f39c63e71f55a7a570ec5e9'),
    ('navigate', 0x403c0464, 16, 'f6cefc70ffdb159bac2c5e629dd86637f8fb701a59dc51f827ffd429a3ba3d31'),
)

# C2.01 directory wrappers from the previous Z63 port's serialized read path.
DIRECTORY_CALLS = {'open': 0x402e695c, 'next': 0x402e6a0c, 'close': 0x402e6a5c}
JOURNAL_CALLS = (
    ('open', 0x402e3674, 96, 'a06921944206e714eec637b7e697852e152841aceab1e39b476bc123db37b407'),
    ('write', 0x402e37e0, 108, 'e8e49a316f3abbed4a947956b84e085a1b2e1509a9fbe8dca0484204b8e77d13'),
    ('remove', 0x402e673c, 72, '26cd8246cea1c8210cf8cf032804c52086f088f946a0f5f7e75492cbd3753beb'),
)
RAW_CALLS = (
    ('setting_get', 0x403ffcd0, 4, '46ddad87c3894407756c6f2563431fa6563d5a8dad4e12ec7dce2b0c04c308a8'),
    ('index_get', 0x40505ac0, 268, '057774775ba5745c7c77639e95325be38d120b87e448ed56b824de112557f1c6'),
    ('index_set', 0x404fc5b8, 332, '85bc8d554fc44489c0d94be6cd55a2734c3948a4a3966047997c4c8ce1b9a5a7'),
    (None, 0x403ffce8, 8, '5e4289e16254b4bb1aa35f4e59f8b363714a650a6c2a6dd81b26c04d4d5fb6b7'),
    (None, 0x42bb5e9a, 13, '304a9d6bbab711eb0f4ed17966632925eb8c15cde686316254154f8f0898e401'),
)
WORKER_ENTRY_POINTS = ('fx_z63_worker_start', 'fx_z63_worker_request_stop',
                       'fx_z63_worker_phase', 'fx_z63_worker_ui_receipts')
COLOR_READ_LEAF = 0x41006700
COLOR_WRITE_LEAF = 0x403ffcd4
COLOR_WINDOWS = (
    (COLOR_READ_LEAF, 0xe8, 'c755965e4e4d48e574ae1a0b7b17b231ad7cba6c7429fa8642110d7f6c78c790'),
    (0x41007760, 28, '78b71edcee72599955198253e47da2d6f9fc4412d397b7e1629500c85d20a311'),
    (0x41003D6C, 24, 'b12bbc51b1565b62f22ab26ff47a846ffb3d8e3d50e71ce950cd2598b0b95c2a'),
    (0x410A236C, 16, 'ef4945e7c4022c3dae585bea96efc502415a4d264ea4819ad6b2b26eed60938d'),
    (0x410A2544, 20, 'c2b87aa96acb8aa728fa0fb9aaf0cccace63b82e4b6045a5db8b90712259b518'),
    (0x410A55EC, 40, '50765d81e336138014fcbe998139b8671836f8cb12579772c6afa6bc268cf4bb'),
    (0x441D4AF8, 36, '1423980428226cc1fbd42142d49c0e5a670d37d9af907202a2b5825a6d477c58'),
    (0x40608864, 52, '447ea43303eb2b8a1beb0f9360221eba4e8a63206d9c7546d78ca8ade0cf8030'),
    (0x4061A254, 64, 'c92564a9f4b63250f40fd06e6d00cf950414f4d2ef706cd3ebc92c7c5702ab82'),
)

VIDEO_CALLS = (
    ('get', 0x41006700, 232, 'c755965e4e4d48e574ae1a0b7b17b231ad7cba6c7429fa8642110d7f6c78c790'),
    ('set', 0x403ffcd4, 4, 'd0550cd0859c0d7954b373bebe773846df3ed118679a5f808dfe3845e0425df7'),
    ('monitor', 0x403ff684, 40, '530343a0877ed5c700f33415f54c93d1694df9fe490dd30fa4942df8c83783c1'),
    (None, 0x410df3d0, 180, 'eded3cc5b8f148762ec9ca7422ca12df3c2b40a5a321f650787e77f5a2465aed'),
    (None, 0x40e45a00, 148, '71486127cb04be1dd64388bd728e95686b3a45ca813ed84b1a7b78fd8e3b8b36'),
    (None, 0x4059d1b4, 48, '61951778c4e2bf076afc998200b417d08fb24a11a50fe798b973385a139406ae'),
)

RECORD_ROUTES = (
    (0x40e705bc, 0x9407592c, 1, 'fx_z63_record_resv_gate'),
    (0x40e709f0, 0x9407586c, 1, 'fx_z63_record_release_gate'),
    (0x40e7eb10, 0x94076ef7, 1, 'fx_z63_record_pair_gate'),
    (0x4104452c, 0x94005870, 1, 'fx_z63_record_pair_gate'),
    (0x41058bcc, 0x940006c8, 1, 'fx_z63_record_pair_gate'),
    (0x41058e20, 0x94000633, 1, 'fx_z63_record_pair_gate'),
    (0x4105a338, 0x940000ed, 1, 'fx_z63_record_pair_gate'),
    (0x4105ee5c, 0x97ffee24, 1, 'fx_z63_record_pair_gate'),
    (0x4105f1e4, 0x97ffed42, 1, 'fx_z63_record_pair_gate'),
    (0x40412770, 0x14311fdf, 0, 'fx_z63_record_pair_gate'),
    (0x40cc56a0, 0x97feb1f2, 1, 'fx_z63_record_reg_gate'),
    (0x40cc4e60, 0x97feb402, 1, 'fx_z63_record_bld_gate'),
    (0x40e5ad54, 0x97f9a6fa, 1, 'fx_z63_record_stop_gate'),
    (0x41054498, 0x9400298e, 1, 'fx_z63_record_ead0_gate'),
    (0x41054e68, 0x9400271a, 1, 'fx_z63_record_ead0_gate'),
    (0x41054f50, 0x940026e0, 1, 'fx_z63_record_ead0_gate'),
    (0x41055374, 0x940025d7, 1, 'fx_z63_record_ead0_gate'),
    (0x410555f8, 0x94002536, 1, 'fx_z63_record_ead0_gate'),
    (0x41054d38, 0x94002777, 1, 'fx_z63_record_eb14_gate'),
    (0x41054e20, 0x9400273d, 1, 'fx_z63_record_eb14_gate'),
    (0x402fcd78, 0x97fffc3b, 1, 'fx_z63_record_rate_gate'),
    (0x402fd5ac, 0x97fffa2e, 1, 'fx_z63_record_rate_gate'),
    (0x402ffe0c, 0x97fff016, 1, 'fx_z63_record_rate_gate'),
    (0x402fb934, 0x1400014c, 0, 'fx_z63_record_rate_gate'),
    (0x4105d738, 0x1400016a, 0, 'fx_z63_record_geom_d738'),
    (0x4105dcf0, 0x14000126, 0, 'fx_z63_record_geom_dcf0'),
    (0x4105df5c, 0x14000085, 0, 'fx_z63_record_geom_df5c'),
)

NRAW_ROUTES = (
    (0x40e678c4, 0x94000112, 1, 'fx_z63_nraw_budget_gate'),
    (0x40e67a4c, 0x940000b0, 1, 'fx_z63_nraw_budget_gate'),
)

# Card-slot task op-8 arm: the one BL 0x402E6474 every recorded byte goes
# through. The gate only counts when the Fenestra master switch is On.
MOVIE_TRACE_ROUTES = (
    (0x402e2704, 0x94000f5c, 1, 'fx_z63_movie_write_trace_gate'),
)
MOVIE_TRACE_FLAGS = (
    '--defsym=fx_z63_movie_stock_write=0x402e6474',
)

H265_SITES = (
    (0x402fbfcc, 0x4163b5c0, 0, 'fx_z63_h265_selector_gate'),
    (0x402ff284, 0x402ffa48, 1, 'fx_z63_h265_rate_gate'),
)
PC_TARGETS = {
    'pc.mark': 'fx_z63_pc_mark',
    'pc.keep': 'fx_z63_pc_keep_gate',
    'pc.restore': 'fx_z63_pc_restore_gate',
    'pc.fill': 'fx_z63_pc_fill',
}
PC_FLAGS = (
    '--defsym=fx_z63_pc_stock_mark=0x40f703d4',
    '--defsym=fx_z63_pc_stock_free=0x41045c14',
    '--defsym=fx_z63_pc_stock_now=0x40c7a5f0',
    '--defsym=fx_z63_pc_stock_fill=0x40e91e44',
)

DESQ_TARGETS = {
    'desq.window.view': 'fx_z63_desq_window',
    'desq.window.frame': 'fx_z63_desq_window',
    'desq.mask.a': 'fx_z63_desq_mask_gate',
    'desq.mask.b': 'fx_z63_desq_mask_gate',
    'desq.af.0': 'fx_z63_desq_af',
    'desq.af.1': 'fx_z63_desq_af',
    'desq.af.2': 'fx_z63_desq_af',
    'desq.af.3': 'fx_z63_desq_af',
    'desq.touch.0': 'fx_z63_desq_touch',
    'desq.touch.1': 'fx_z63_desq_touch',
    'desq.touch.2': 'fx_z63_desq_touch',
    'desq.touch.3': 'fx_z63_desq_touch',
    'desq.touch.4': 'fx_z63_desq_touch',
    'desq.lit': 'fx_z63_desq_lit',
}
DESQ_FLAGS = (
    '--defsym=fx_z63_desq_stock_window=0x411894d8',
    '--defsym=fx_z63_desq_stock_af=0x40394e88',
    '--defsym=fx_z63_desq_stock_touch=0x4045c1fc',
    '--defsym=fx_z63_desq_stock_lit=0x403ff1b0',
    '--defsym=fx_z63_desq_stock_memcmp=0x4163b3c0',
)
ITEM51_RUNTIME_TARGETS = {
    'nlog.nr.r115': ('fx_z63_nlog_nr_r115', 1),
    'nlog.nr.frame': ('fx_z63_nlog_nr_frame', 1),
    'viewassist.matrix': ('fx_z63_view_assist_matrix', 0),
    'viewassist.curve': ('fx_z63_view_assist_curves', 0),
}
ITEM51_RUNTIME_FLAGS = (
    '--defsym=fx_z63_nlog_nr_stock_r115=0x403ffcd0',
    '--defsym=fx_z63_nlog_nr_stock_level=0x40f0c1d8',
    '--defsym=fx_z63_nlog_nr_stock_frame=0x40f1d988',
    '--defsym=fx_z63_view_assist_matrix_resume=0x402d8ed0',
    '--defsym=fx_z63_view_assist_curve_resume=0x402d9060',
)
BL_TARGETS = {
    'bl.gain': ('fx_z63_blacklevel_gain', False),
    'bl.publish': ('fx_z63_blacklevel_publish', True),
    'bl.pass': ('fx_z63_blacklevel_pass', True),
    'bl.start.a': ('fx_z63_blacklevel_start', True),
    'bl.start.b': ('fx_z63_blacklevel_start', True),
    'bl.capture': ('fx_z63_blacklevel_capture', True),
    'bl.menu.row_show': ('fx_z63_bl_menu_row_show', True),
    'bl.menu.row_value': ('fx_z63_bl_menu_row_value', True),
    'bl.menu.offset': ('fx_z63_bl_menu_offset', True),
    'bl.menu.addable.a': ('fx_z63_bl_menu_addable', True),
    'bl.menu.addable.b': ('fx_z63_bl_menu_addable', True),
}
BL_FLAGS = (
    '--defsym=fx_z63_bl_stock_gain=0x4116d4dc',
    '--defsym=fx_z63_bl_stock_send=0x4116d570',
    '--defsym=fx_z63_bl_stock_publish=0x41169ac0',
    '--defsym=fx_z63_bl_stock_pass=0x4116a4e0',
    '--defsym=fx_z63_bl_stock_dispatch=0x4116d0b8',
    '--defsym=fx_z63_bl_stock_row_state=0x403c2f78',
    '--defsym=fx_z63_bl_stock_row_value=0x4052c900',
    '--defsym=fx_z63_bl_stock_cs_offset=0x4052e988',
    '--defsym=fx_z63_bl_stock_addable=0x405a81d8',
)
AF_OVERLAY_TARGETS = {
    'af.gate.photo': ('fx_z63_af_overlay_gate_context', True),
    'af.gate.video': ('fx_z63_af_overlay_gate_context', True),
}
AF_OVERLAY_FLAGS = (
    '--defsym=fx_z63_af_overlay_stock_context=0x40509bdc',
    '--defsym=fx_z63_af_overlay_stock_setting_get=0x403ffcd0',
)
H265_FLAGS = (
    '--defsym=fx_z63_h265_stock_copy=0x4163b5c0',
    '--defsym=fx_z63_h265_stock_rate=0x402ffa48',
)
WAV_FLAGS = (
    '--defsym=fx_z63_wav_stock_play=0x40e40b2c',
)

OPENGATE_ROUTES = (
    ('frame.cursor', 'fx_z63_frame_cursor'),
    ('frame.mark', 'fx_z63_frame_mark'),
    ('frame.select', 'fx_z63_frame_select'),
    ('frame.row.50k6', 'fx_z63_frame_row_state'),
    ('frame.row.30k6', 'fx_z63_frame_row_state'),
    ('frame.row.25k6', 'fx_z63_frame_row_state'),
    ('frame.row.24k6', 'fx_z63_frame_row_state'),
    ('frame.row.504k', 'fx_z63_frame_row_state'),
    ('frame.row.304k', 'fx_z63_frame_row_state'),
    ('frame.row.254k', 'fx_z63_frame_row_state'),
    ('frame.row.244k', 'fx_z63_frame_row_state'),
    ('geom.plan.bl', 'fx_z63_opengate_plan'),
    ('geom.plan.tail', 'fx_z63_opengate_plan'),
    ('nraw.header.0', 'fx_z63_opengate_nraw_header'),
    ('nraw.header.1', 'fx_z63_opengate_nraw_header'),
    ('imenu.strip', 'fx_z63_imenu_strip'),
    ('imenu.labels', 'fx_z63_imenu_labels'),
    ('imenu.title0', 'fx_z63_imenu_bind0'),
    ('imenu.title1', 'fx_z63_imenu_bind1'),
    ('imenu.cur', 'fx_z63_imenu_dial_cur_gate'),
    ('imenu.prev', 'fx_z63_imenu_prev'),
    ('imenu.next', 'fx_z63_imenu_next'),
    ('imenu.apply', 'fx_z63_imenu_apply'),
    ('imenu.match', 'fx_z63_imenu_match'),
)
OPENGATE_FLAGS = (
    '--defsym=fx_z63_og_stock_row_state=0x403c2f78',
    '--defsym=fx_z63_og_stock_cursor=0x403c0f8c',
    '--defsym=fx_z63_og_stock_mark=0x403c0ffc',
    '--defsym=fx_z63_og_stock_lookup=0x403fefe0',
    '--defsym=fx_z63_og_stock_plan=0x4105d07c',
    '--defsym=fx_z63_og_stock_nraw_header=0x4109e61c',
    '--defsym=fx_z63_im_stock_strip=0x404c5e28',
    '--defsym=fx_z63_im_stock_labels=0x404793e4',
    '--defsym=fx_z63_im_stock_match=0x40506010',
    '--defsym=fx_z63_im_stock_prev=0x40504c14',
    '--defsym=fx_z63_im_stock_next=0x40504c88',
    '--defsym=fx_z63_im_stock_apply=0x403ffcec',
    '--defsym=fx_z63_im_stock_bind=0x404054fc',
    '--defsym=fx_z63_im_stock_clear=0x40405598',
    '--defsym=fx_z63_im_stock_set=0x40409f44',
    '--defsym=fx_z63_im_stock_text_store=0x404066c8',
)

RECORD_FLAGS = (
    '--defsym=fx_z63_record_stock_reserve=0x41046a6c',
    '--defsym=fx_z63_record_stock_pair=0x4105a6ec',
    '--defsym=fx_z63_record_stock_writer=0x40c71e68',
    '--defsym=fx_z63_record_stock_stop=0x40cc493c',
    '--defsym=fx_z63_record_stock_ead0=0x4105ead0',
    '--defsym=fx_z63_record_stock_eb14=0x4105eb14',
    '--defsym=fx_z63_record_stock_rate=0x402fbe64',
    '--defsym=fx_z63_record_stock_nctg=0x40707244',
    '--defsym=fx_z63_record_stock_release=0x41046ba0',
    '--defsym=fx_z63_record_geom_dce0=0x4105dce0',
    '--defsym=fx_z63_record_geom_e188=0x4105e188',
    '--defsym=fx_z63_record_geom_e184=0x4105e184',
    '--defsym=fx_z63_record_geom_e170=0x4105e170',
)

PRO_RES_SITES = (
    (0x40d22b7c, 0x40d220d4, 'fx_z63_prores_type_gate'),
    (0x40cefd38, 0x40ce5c60, 'fx_z63_prores_template_gate'),
)
PRO_RES_FLAGS = (
    '--defsym=fx_z63_prores_stock_type=0x40d220d4',
    '--defsym=fx_z63_prores_stock_template=0x40ce5c60',
    '--defsym=fx_z63_prores_stock_fourcc=0x40ce5e04',
    '--defsym=fx_z63_prores_stock_nctg=0x40707038',
)


def video_flags(original):
    flags = []
    for name, address, size, digest in VIDEO_CALLS:
        if sha(original[address-BASE:address-BASE+size]) != digest:
            raise ValueError(f'Z6III C2.01 video preimage differs at {address:#x}')
        if name:
            flags.append(f'--defsym=fx_z63_video_native_{name}={address:#x}')
    return flags


def abs_stub(name, address):
    return (
        '.p2align 3', f'.global {name}', f'{name}:',
        'ldr x16,1f', 'br x16', f'1: .quad {address:#x}',
    )


def defsym_stubs(flags):
    code, rest = [], []
    for flag in flags:
        if flag.startswith('--defsym='):
            sym, val = flag[9:].split('=', 1)
            code.extend(abs_stub(sym, int(val, 0)))
        else:
            rest.append(flag)
    return code, rest


def gate(name, target, fallback):
    return (
        '.p2align 2', f'z63_{name}_gate:',
        'adrp x16,fx_card_port_phase', 'add x16,x16,:lo12:fx_card_port_phase',
        'ldar w17,[x16]', 'cbz w17,1f', 'ldp x16,x17,[sp],#16', f'b {target}',
        '1:', 'ldp x16,x17,[sp],#16', f'b {fallback}',
    )


def menu_routes(original):
    code, routes, flags = [], [], []
    for name, address, length, digest in MENU_ROUTES:
        offset = address - BASE
        window = original[offset:offset + length]
        if sha(window) != digest:
            raise ValueError(f'Z6III C2.01 menu {name} preimage differs')
        # The first instruction of all four verified windows is PC independent.
        first = int.from_bytes(window[:4], 'little')
        fallback = f'fx_z63_{name}_original'
        resume = f'fx_z63_{name}_resume'
        code.extend((*gate(name, f'fx_z63_menu_{name}', fallback),
                     f'.global {fallback}', f'{fallback}:', f'.inst {first:#x}', f'b {resume}',
                     *abs_stub(resume, address + 4)))
        routes.append((address, first, 0, f'z63_{name}_gate', True))
    return code, routes, flags


def ptp_routes(original, out):
    report = verify_ptp(original)
    code, routes, flags = [], [], []
    for name, address, length, digest in PTP_HOOKS:
        window = original[address - BASE:address - BASE + length]
        first = int.from_bytes(window[:4], "little")
        fallback = f"fx_z63_ptp_original_{name}"
        wrapper = f"fx_z63_ptp_{name}"
        code.extend(gate("ptp_" + name, wrapper, fallback))
        routes.append((address, first, 0, f"z63_ptp_{name}_gate", True))
        (out / f"fx_z63_ptp_original_{name}.inc").write_text(
            ".byte " + ",".join(str(b) for b in window[:4]) + "\n", encoding="ascii")
    flags.extend((
        f"--defsym=FX_Z63_PTP_LOOKUP_RESUME={PTP_HOOKS[0][1] + 4:#x}",
        f"--defsym=FX_Z63_PTP_SESSION_RESUME={PTP_HOOKS[1][1] + 4:#x}",
        f"--defsym=FX_Z63_PTP_OPERATIONS_RESUME={PTP_HOOKS[2][1] + 4:#x}",
    ))
    header = [
        "#ifndef FX_Z63_PTP_PROFILE_H",
        "#define FX_Z63_PTP_PROFILE_H",
        f"#define FX_Z63_PTP_SESSION_ADDRESS {PTP_SESSION_ADDRESS:#x}ULL",
        f"#define FX_Z63_PTP_OPERATIONS_ADDRESS {PTP_OPERATIONS_ADDRESS:#x}ULL",
        f"#define FX_Z63_PTP_OPERATIONS_CAPACITY {PTP_OPERATIONS_CAPACITY:#x}u",
        f"#define FX_Z63_PTP_PAYLOAD_ADDRESS {PTP_PAYLOAD_ADDRESS:#x}ULL",
        f"#define FX_Z63_PTP_CAPACITY_ADDRESS {PTP_CAPACITY_ADDRESS:#x}ULL",
        f"#define FX_Z63_PTP_INCOMING_ADDRESS {PTP_INCOMING_ADDRESS:#x}ULL",
        f"#define FX_Z63_PTP_RESPONSE_ADDRESS {PTP_RESPONSE_ADDRESS:#x}ULL",
        f"#define FX_Z63_PTP_SEND_ADDRESS {PTP_SEND_ADDRESS:#x}ULL",
        f"#define FX_Z63_PTP_RUNTIME_WORD_COUNT {len(PTP_RUNTIME_WORDS)}u",
        "#define FX_Z63_PTP_RUNTIME_CHECKS(X) \\",
    ]
    for index, (address, word) in enumerate(PTP_RUNTIME_WORDS):
        suffix = "\\" if index + 1 < len(PTP_RUNTIME_WORDS) else ""
        header.append(
            f"    X({address:#x}ULL, {word:#x}U); {suffix}")
    header.append("#endif")
    (out / "z63_ptp_profile.h").write_text("\n".join(header) + "\n", encoding="ascii")
    return code, routes, flags, report


def debug_profile(out):
    header = [
        "#ifndef FX_Z63_DEBUG_PROFILE_H",
        "#define FX_Z63_DEBUG_PROFILE_H",
        "#define FX_Z63_DEBUG_EVENT_GROUP_FN 0x403eddf0ULL",
        "#define FX_Z63_DEBUG_EVENT_SET_FN 0x403edebcULL",
        f"#define FX_Z63_DEBUG_RUNTIME_WORD_COUNT {len(DEBUG_RUNTIME_CHECKS)}u",
        "#define FX_Z63_DEBUG_RUNTIME_CHECKS(X) \\",
    ]
    for index, (address, word) in enumerate(DEBUG_RUNTIME_CHECKS):
        suffix = "\\" if index + 1 < len(DEBUG_RUNTIME_CHECKS) else ""
        header.append(f"    X({address:#x}ULL, {word:#x}U); {suffix}")
    header.append("#endif")
    (out / "z63_debug_profile.h").write_text("\n".join(header) + "\n", encoding="ascii")


def nvm_routes(original, out):
    spec = inspect_nvm_guard(TARGET, original)
    code, routes, flags = [], [], []
    for name in ('write_schema', 'write_block', 'erase_block'):
        site = spec[f'{name}_site']
        first = int.from_bytes(bytes.fromhex(spec[f'{name}_before']), 'little')
        entry, tail = f'z63_nvm_{name}', f'z63_nvm_{name}_tail'
        code.extend(('.p2align 2', f'{entry}:', 'stp x29,x30,[sp,#-80]!',
                     'stp x0,x1,[sp,#16]', 'stp x2,x3,[sp,#32]', 'stp x4,x5,[sp,#48]', 'stp x6,x7,[sp,#64]',
                     'bl fx_z63_nvm_should_block', 'cbz w0,1f', 'mov w0,#1', 'ldp x29,x30,[sp],#80', 'ret',
                     '1:', 'ldp x0,x1,[sp,#16]', 'ldp x2,x3,[sp,#32]', 'ldp x4,x5,[sp,#48]', 'ldp x6,x7,[sp,#64]',
                     'ldp x29,x30,[sp],#80', f'.inst {first:#x}', f'b {tail}',
                     *abs_stub(tail, site + 4)))
        routes.append((site, first, 0, entry, False))
    (out/'z63_nvm_profile.h').write_text(
        f'#define FX_Z63_NVM_LO UINT64_C({spec["mask_lo"]:#x})\n'
        f'#define FX_Z63_NVM_HI UINT64_C({spec["mask_hi"]:#x})\n', encoding='ascii')
    return code, routes, flags


def record_routes(original):
    routes = []
    for site, before, link, gate in RECORD_ROUTES:
        if int.from_bytes(original[site-BASE:site-BASE+4], 'little') != before:
            raise ValueError(f'Z6III C2.01 recording preimage differs at {site:#x}')
        routes.append((site, before, link, gate, False))
    return routes


def nraw_routes(original):
    routes = []
    for site, before, link, gate in NRAW_ROUTES:
        if int.from_bytes(original[site-BASE:site-BASE+4], 'little') != before:
            raise ValueError(f'Z6III C2.01 N-RAW budget preimage differs at {site:#x}')
        routes.append((site, before, link, gate, False))
    return routes


def movie_trace_routes(original):
    routes = []
    for site, before, link, gate in MOVIE_TRACE_ROUTES:
        if int.from_bytes(original[site-BASE:site-BASE+4], 'little') != before:
            raise ValueError(f'Z6III C2.01 card-slot write preimage differs at {site:#x}')
        routes.append((site, before, link, gate, False))
    return routes


def desqueeze_routes():
    words = {name: (site, before, link) for name, site, before, _target, link in ITEM51_SITES}
    routes = []
    for name, target in DESQ_TARGETS.items():
        site, before, link = words[name]
        if not link:
            raise ValueError(f'{name} is not a BL site')
        routes.append((site, before, 1, target, False))
    return routes


def raw_precapture_routes(original):
    routes = []
    for name, site, before, _stock_target, link in PC_SITES:
        if int.from_bytes(original[site-BASE:site-BASE+4], 'little') != before:
            raise ValueError(f'Z6III C2.01 RAW pre-capture preimage differs at {site:#x}')
        routes.append((site, before, 1 if link else 0, PC_TARGETS[name], False))
    name, site, first, resume = PC_ENTRY_SITES[0]
    if int.from_bytes(original[site-BASE:site-BASE+4], 'little') != first:
        raise ValueError(f'Z6III C2.01 RAW pre-capture entry differs at {site:#x}')
    code = [
        *gate('pc_hsfc', 'fx_z63_pc_hsfc', 'fx_z63_pc_hsfc_original'),
        '.global fx_z63_pc_hsfc_original', 'fx_z63_pc_hsfc_original:',
        f'.inst {first:#x}', 'b fx_z63_pc_hsfc_resume',
        *abs_stub('fx_z63_pc_hsfc_resume', resume),
    ]
    routes.append((site, first, 0, 'z63_pc_hsfc_gate', True))
    return code, routes


def wav_shutter_routes(original):
    routes = []
    for name, site, before, target, link in WAV_SITES:
        word = int.from_bytes(original[site-BASE:site-BASE+4], 'little')
        if word != before or word >> 26 != (0x25 if link else 0x05) or \
                bl_word_target(word, site) != target:
            raise ValueError(f'Z6III C2.01 WAV shutter preimage differs at {site:#x}: {name}')
        routes.append((site, word, 1 if link else 0, 'fx_z63_wav_shutter_play', False))
    return routes


def shutter_sound_cave(out, original):
    """Links shutter_sound/ (entry stubs and C handlers) at SHS_CAVE + 0x40 and returns the assembly
    rows the Port copies into that page at attach (wav_shutter.c)."""
    for name, site, before, _label, _resume in WAV_ENTRY_SITES:
        if int.from_bytes(original[site-BASE:site-BASE+4], 'little') != before:
            raise ValueError(f'Z6III C2.01 shutter sound entry differs at {site:#x}: {name}')
    if any(original[WAV_SHS_CAVE-BASE:WAV_SHS_CAVE-BASE+0x1000]):
        raise ValueError(f'Z6III C2.01 shutter sound cave page {WAV_SHS_CAVE:#x} is not zero')
    resume = {label: at for _n, _s, _b, label, at in WAV_ENTRY_SITES}
    src = ROOT/'src/platform/z63_c201/shutter_sound'
    entry_obj, handler_obj, elf, script, raw = (out/f'shs_cave.{ext}' for ext in ('entry.o', 'handler.o', 'elf', 'ld', 'bin'))
    run('clang', '--target=aarch64-none-elf', '-mgeneral-regs-only', '-c', src/'shs_entry.S', '-o', entry_obj)
    run('clang', '--target=aarch64-none-elf', '-std=c11', '-Os', '-ffreestanding', '-fno-builtin',
        '-mgeneral-regs-only', '-fno-stack-protector', '-fno-pic', '-mcmodel=tiny', '-fno-unwind-tables',
        '-fno-asynchronous-unwind-tables', '-mstrict-align', '-ffixed-x18', '-fno-jump-tables',
        '-Wall', '-Wextra', '-Werror', '-c', src/'shs_handler.c', '-o', handler_obj)
    script.write_text(f'API_NEXT = {resume["shs_api"]:#x};\nPCM_NEXT = {resume["shs_pcm"]:#x};\n'
                      f'SECTIONS {{ . = {WAV_SHS_CAVE + 0x40:#x}; .cave : {{ *(.cave) *(.cave.*) }} '
                      '/DISCARD/ : { *(.text) *(.text.*) *(.data) *(.data.*) *(.bss) *(.bss.*) '
                      '*(.comment) *(.note*) } }\n'
                      'ASSERT(SIZEOF(.cave) <= 0xFC0, "shutter cave exceeds 0xFC0 bytes")\n', encoding='ascii')
    run('ld.lld', '-T', script, '-nostdlib', '-static', '-e', 'shs_api', entry_obj, handler_obj, '-o', elf)
    allocated = [m.group(1) for m in re.finditer(      # llvm-objdump -h: idx name size vma TEXT|DATA|BSS
        r'^\s*\d+\s+(\S+)\s+[0-9a-f]+\s+[0-9a-f]+\s+(?:TEXT|DATA|BSS)', run('llvm-objdump', '-h', elf), re.M)]
    if allocated != ['.cave']:
        raise ValueError(f'shutter sound cave: allocated sections {allocated}, only .cave is copied')
    run('llvm-objcopy', '-O', 'binary', '-j', '.cave', elf, raw)
    blob = raw.read_bytes()
    labels = {}
    for line in run('llvm-nm', '--defined-only', elf).splitlines():
        fields = line.split()
        if len(fields) == 3:
            labels[fields[2]] = int(fields[0], 16)
    entries = [labels[label] for _n, _s, _b, label, _r in WAV_ENTRY_SITES]
    if not blob or len(blob) > 0x1000 - 0x40 or \
            any(not WAV_SHS_CAVE + 0x40 <= at < WAV_SHS_CAVE + 0x40 + len(blob) or at & 3 for at in entries):
        raise ValueError('shutter sound cave layout')
    rows = ['.section .rodata.fx_z63_shs_cave,"a",%progbits', '.p2align 3',
            '.global fx_z63_shs_layout', 'fx_z63_shs_layout:',
            f'.quad {WAV_SHS_CAVE:#x},' + ','.join(f'{at:#x}' for at in entries),
            f'.word {len(blob)},0', '.global fx_z63_shs_blob', 'fx_z63_shs_blob:']
    rows += ['.byte ' + ','.join(str(x) for x in blob[i:i + 16]) for i in range(0, len(blob), 16)]
    return rows


VO_CAVE = 0x417fd000   # 0x417e0000..0x417fa000 is the handheld guide's
VO_SITE, VO_SITE_STOCK = 0x40ce5b70, 0xd100c3ff     # tkhd matrix copy: sub sp, sp, #0x30


def video_orient_cave(out, original):
    """Links video_orient_cave.S at VO_CAVE + 0x40 (the handler returns to
    VO_SITE + 4) and returns the assembly rows the Port copies into that page
    at attach (video_orient.c)."""
    if int.from_bytes(original[VO_SITE-BASE:VO_SITE-BASE+4], 'little') != VO_SITE_STOCK:
        raise ValueError(f'Z6III C2.01 portrait video site differs at {VO_SITE:#x}')
    if any(original[VO_CAVE-BASE:VO_CAVE-BASE+0x1000]):
        raise ValueError(f'Z6III C2.01 portrait video cave page {VO_CAVE:#x} is not zero')
    obj, elf, script, raw = (out/f'vo_cave.{ext}' for ext in ('o', 'elf', 'ld', 'bin'))
    run('clang', '--target=aarch64-none-elf', '-c', ROOT/'src/platform/z63_c201/video_orient_cave.S', '-o', obj)
    script.write_text(f'COPY_NEXT = {VO_SITE + 4:#x};\n'
                      f'SECTIONS {{ . = {VO_CAVE + 0x40:#x}; .cave : {{ *(.cave) }} '
                      '/DISCARD/ : { *(.text) *(.data) *(.bss) } }\n', encoding='ascii')
    run('ld.lld', '-T', script, obj, '-o', elf)
    run('llvm-objcopy', '-O', 'binary', '-j', '.cave', elf, raw)
    blob = raw.read_bytes()
    labels = {}
    for line in run('llvm-nm', '--defined-only', elf).splitlines():
        fields = line.split()
        if len(fields) == 3:
            labels[fields[2]] = int(fields[0], 16)
    entry = labels['vo_copy']
    if not blob or len(blob) > 0x1000 - 0x40 or entry & 3 or \
            not VO_CAVE + 0x40 <= entry < VO_CAVE + 0x40 + len(blob):
        raise ValueError('portrait video cave layout')
    rows = ['.section .rodata.fx_z63_vo_cave,"a",%progbits', '.p2align 3',
            '.global fx_z63_vo_layout', 'fx_z63_vo_layout:',
            f'.quad {VO_CAVE:#x},{entry:#x}',
            f'.word {len(blob)},0', '.global fx_z63_vo_blob', 'fx_z63_vo_blob:']
    rows += ['.byte ' + ','.join(str(x) for x in blob[i:i + 16]) for i in range(0, len(blob), 16)]
    return rows


THEME_DIR = 'src/platform/z63_c201/theme/theme'


def theme_generate(out, firmware):
    """Builds the theme handlers (tcave, tpal, tbg) at their fixed addresses
    and writes fw_theme.h and tcave_blob.h from the stock image with the
    theme loader's own gen.py, as its build_theme.sh does."""
    gen = out/'theme_gen'
    gen.mkdir(exist_ok=True)
    src = ROOT/THEME_DIR
    cc = ('clang', '--target=aarch64-none-elf', '-march=armv8-a')
    run(*cc, '-c', src/'tcave.S', '-o', gen/'tcave.o')
    run('ld.lld', '-T', src/'tcave.ld', '-e', '0', '-o', gen/'tcave.elf', gen/'tcave.o')
    run('llvm-objcopy', '-O', 'binary', '--only-section=.cave', gen/'tcave.elf', gen/'tcave.bin')
    run(*cc, '-c', src/'tpal.S', '-o', gen/'tpal.o')
    run('ld.lld', '-T', src/'tpal.ld', '-e', '0', '-o', gen/'tpal.elf', gen/'tpal.o')
    run('llvm-objcopy', '-O', 'binary', '--only-section=.pal', gen/'tpal.elf', gen/'tpal.bin')
    run(*cc, '-c', src/'tbg.S', '-o', gen/'tbg_s.o')
    run(*cc, '-ffreestanding', '-fno-builtin', '-fno-common', '-fno-stack-protector',
        '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-fno-pic', '-mcmodel=small',
        '-mgeneral-regs-only', '-fno-jump-tables', '-O2', '-ffunction-sections', '-Wall', '-Wextra',
        '-c', src/'tbg.c', '-o', gen/'tbg_c.o')
    run('ld.lld', '-T', src/'tbg.ld', '-e', '0', '-o', gen/'tbg.elf', gen/'tbg_s.o', gen/'tbg_c.o')
    run('llvm-objcopy', '-O', 'binary', '--only-section=.bgc', gen/'tbg.elf', gen/'tbg.bin')
    run(sys.executable, '-I', src/'gen.py', gen/'tcave.elf', gen/'tcave.bin', firmware, gen,
        gen/'tpal.elf', gen/'tpal.bin', gen/'tbg.elf', gen/'tbg.bin')
    return gen


GUIDE_DIR = 'src/platform/z63_c201/guide'


def guide_generate(out, firmware):
    """Builds the handheld guide's cave (linked at 0x417e0040) and writes
    gcave_blob.h and fw_guide.h from the stock image with the guide's own
    gen.py, as guide.wlm's gen.sh does."""
    gen = out/'guide_gen'
    gen.mkdir(exist_ok=True)
    src = ROOT/GUIDE_DIR
    gc = ('clang', '--target=aarch64-none-elf', '-march=armv8-a', '-mgeneral-regs-only',
          '-mstrict-align', '-mno-outline-atomics', '-ffreestanding', '-fno-builtin', '-fno-common',
          '-fno-stack-protector', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables', '-fno-pic',
          '-fno-jump-tables', '-mcmodel=small', '-Os', '-Wall', '-Wextra', f'-I{src}')
    run(*gc, '-c', src/'cave'/'gcave_entry.S', '-o', gen/'gcave_entry.o')
    run(*gc, '-c', src/'cave'/'gcave.c', '-o', gen/'gcave_c.o')
    run('ld.lld', '-T', src/'cave'/'gcave.ld', '-e', '0', '-o', gen/'gcave.elf',
        gen/'gcave_entry.o', gen/'gcave_c.o')
    run('llvm-objcopy', '-O', 'binary', '--only-section=.cave', gen/'gcave.elf', gen/'gcave.bin')
    run(sys.executable, '-I', src/'cave'/'gen.py', gen/'gcave.elf', gen/'gcave.bin', firmware, gen)
    return gen


def item51_runtime_routes():
    words = {name: (site, before, link) for name, site, before, _target, link in ITEM51_SITES}
    routes = []
    for name, (target, link) in ITEM51_RUNTIME_TARGETS.items():
        site, before, expected = words[name]
        if expected != link:
            raise ValueError(f'{name} link mode differs')
        routes.append((site, before, link, target, False))
    return routes


def blacklevel_routes():
    words = {name: (site, before, link) for name, site, before, _target, link in ITEM51_SITES}
    routes = []
    for name, (target, link) in BL_TARGETS.items():
        site, before, actual_link = words[name]
        if bool(actual_link) != link:
            raise ValueError(f'{name} link flag differs')
        routes.append((site, before, 1 if link else 0, target, False))
    return routes


def af_overlay_routes():
    words = {name: (site, before, link)
             for name, site, before, _target, link in ITEM51_SITES}
    routes = []
    for name, (target, link) in AF_OVERLAY_TARGETS.items():
        site, before, actual_link = words[name]
        if bool(actual_link) != link:
            raise ValueError(f'{name} link flag differs')
        routes.append((site, before, 1 if link else 0, target, False))
    return routes


def opengate_routes(original):
    by_name = {name: (site, word, link)
               for name, site, word, _target, link in ITEM51_SITES}
    routes = []
    for name, target in OPENGATE_ROUTES:
        site, word, link = by_name[name]
        if int.from_bytes(original[site-BASE:site-BASE+4], 'little') != word:
            raise ValueError(f'Z6III C2.01 Open Gate preimage differs at {site:#x}')
        routes.append((site, word, 1 if link else 0, target, False))
    return routes


def bl_word_target(word, site):
    immediate = word & 0x03ffffff
    if immediate & 0x02000000:
        immediate -= 0x04000000
    return (site + (immediate << 2)) & 0xffffffffffffffff


def prores_routes(original):
    routes = []
    for site, target, gate in PRO_RES_SITES:
        word = int.from_bytes(original[site-BASE:site-BASE+4], 'little')
        if word >> 26 != 0x25 or bl_word_target(word, site) != target:
            raise ValueError(f'Z6III C2.01 ProRes writer preimage differs at {site:#x}')
        routes.append((site, word, 1, gate, False))
    return routes


def h265_routes(original):
    routes = []
    for site, target, link, gate in H265_SITES:
        word = int.from_bytes(original[site-BASE:site-BASE+4], 'little')
        if word >> 26 not in (0x05, 0x25) or bl_word_target(word, site) != target:
            raise ValueError(f'Z6III C2.01 H.265 preimage differs at {site:#x}')
        routes.append((site, word, link, gate, False))
    return routes


def build(firmware, core_dir, destination, *, prores_writer=None, h265_quality=None,
          overwrite=False, timeout=180):
    if prores_writer is None:
        prores_writer = os.environ.get('FENESTRA_Z63_PRO_RES_WRITER') != '0'
    # Item 51 makes the five H.265 tiers part of the C2.01 video menu.  The
    # Fenestra master switch, which defaults Off, still keeps stock active.
    h265_quality = True
    firmware = Path(firmware).resolve(strict=True)
    core_dir = Path(core_dir).resolve(strict=True)
    profile, original = load(firmware)
    item51_preimages = validate_item51(original)
    debug_report = verify_debug_preimages(original)
    debug_preimages = debug_preimage_rows(original)
    pc_preimages = validate_raw_precapture(original)
    wav_preimages = validate_wav_shutter(original)
    c6_preimages = c6_preimages_mod.validate(original)
    c24_preimages = c24_preimages_mod.validate(original)
    for address, size, digest in COLOR_WINDOWS:
        if sha(original[address-BASE:address-BASE+size]) != digest:
            raise ValueError(f'Z6III C2.01 photo color preimage differs at {address:#x}')
    core, payload = read_core(core_dir)
    out = new_output(destination, overwrite=overwrite)
    site, _ = native_inputs(TARGET, profile, original, out)
    boot_before = int.from_bytes(branch(site, LOADER), 'little')
    dispatch = 'fx_z63_card_port_dispatch'
    entries = ('fx_card_port_install', 'fx_card_port_attach', dispatch, *IMPORTS)
    ident = bytes.fromhex(profile['sha256'] + core['core_abi_sha256'])
    menu_code, routes, flags = menu_routes(original)
    pc_code, pc_route_words = raw_precapture_routes(original)
    debug_profile(out)
    ptp_code, ptp_route_words, ptp_flags, ptp_report = ptp_routes(original, out)
    nvm_code, nvm_route_words, nvm_flags = nvm_routes(original, out)
    routes.extend(ptp_route_words)
    flags.extend(ptp_flags)
    routes.extend(nvm_route_words)
    flags.extend(nvm_flags)
    routes.extend(record_routes(original))
    flags.extend(RECORD_FLAGS)
    routes.extend(movie_trace_routes(original))
    flags.extend(MOVIE_TRACE_FLAGS)
    routes.extend(nraw_routes(original))
    if h265_quality:
        routes.extend(h265_routes(original))
        flags.extend(H265_FLAGS)
    routes.extend(desqueeze_routes())
    flags.extend(DESQ_FLAGS)
    routes.extend(pc_route_words)
    flags.extend(PC_FLAGS)
    routes.extend(wav_shutter_routes(original))
    flags.extend(WAV_FLAGS)
    routes.extend(item51_runtime_routes())
    flags.extend(ITEM51_RUNTIME_FLAGS)
    routes.extend(blacklevel_routes())
    flags.extend(BL_FLAGS)
    routes.extend(af_overlay_routes())
    flags.extend(AF_OVERLAY_FLAGS)
    routes.extend(opengate_routes(original))
    flags.extend(OPENGATE_FLAGS)
    if prores_writer:
        routes.extend(prores_routes(original))
        flags.extend(PRO_RES_FLAGS)
    routes.insert(0, (site, boot_before, 0, 'z63_port_gate', True))
    route_rows, wrappers = [], []
    for index, (site_address, before, link, target, checked) in enumerate(routes):
        route_target = target
        if not checked:
            wrapper = f'z63_route_wrap_{index}'
            wrappers.extend(('.p2align 2', f'{wrapper}:', 'ldp x16,x17,[sp],#16', f'b {target}'))
            route_target = wrapper
        route_rows.extend((f'.quad {route_target}',
                           f'.word {site_address:#x},{before:#x},{link},0'))
    source = out/'z63_port.S'
    directory_flags = tuple(f'--defsym=fx_z63_directory_{name}={addr:#x}'
                            for name, addr in DIRECTORY_CALLS.items())
    journal_flags = []
    for name, addr, size, digest in JOURNAL_CALLS:
        if sha(original[addr-BASE:addr-BASE+size]) != digest:
            raise ValueError(f'Z6III C2.01 journal {name} preimage differs')
        journal_flags.append(f'--defsym=fx_z63_journal_native_{name}={addr:#x}')
    raw_flags = []
    for name, addr, size, digest in RAW_CALLS:
        if sha(original[addr-BASE:addr-BASE+size]) != digest:
            raise ValueError(f'Z6III C2.01 RAW quality preimage differs at {addr:#x}')
        if name:
            raw_flags.append(f'--defsym=fx_z63_raw_{name}={addr:#x}')
    worker_flags = tuple(f'--undefined={name}' for name in WORKER_ENTRY_POINTS)
    task_flags = tuple(f'--defsym=fx_z63_native_task_{op}={profile["functions"]["rtos.task."+op]:#x}'
                       for op in ('create', 'resume'))
    abs_flags = (
        f'--defsym=fx_z63_bootstrap_dispatch={LOADER:#x}',
        *flags, *directory_flags,
        f'--defsym=fx_z63_color_read_setting={COLOR_READ_LEAF:#x}',
        f'--defsym=fx_z63_color_write_setting={COLOR_WRITE_LEAF:#x}',
        '--defsym=fx_z63_photo_setting_get=0x403ffcd0',
        '--defsym=fx_z63_photo_setting_set=0x403ffcd4',
        '--defsym=fx_z63_photo_ui_find=0x403c07b8',
        '--defsym=fx_z63_photo_ui_select=0x403c2f78',
        '--defsym=fx_z63_photo_ui_state=0x403bf168',
        '--defsym=fx_z63_photo_ui_item=0x403c0f8c',
        '--defsym=fx_z63_photo_ui_focus=0x403c0ffc',
        '--defsym=fx_z63_photo_ui_stock_enter=0x406087a0',
        '--defsym=fx_z63_nraw_stock_budget=0x40e67d0c',
        '--defsym=fx_z63_pixel_card_rename=0x402e66ec',
        *task_flags, *journal_flags, *raw_flags, *video_flags(original),
    )
    stub_code, link_flags = defsym_stubs(abs_flags)
    source.write_text('\n'.join((
        '.section .fx_card_header,"aw",%progbits', '.p2align 3',
        f'.word {PORT_MAGIC:#x},{PORT_ABI},{HEADER.size},0',
        '.byte '+','.join(map(str, ident)), '.word 0,0,0,0,0,0,0,0',
        '.quad '+','.join(entries),
        '.section .data.fx_card_port_phase,"aw",%progbits', '.p2align 2',
        '.global fx_card_port_phase', 'fx_card_port_phase:', '.word 0',
        '.section .rodata.z63_item51_preimages,"a",%progbits',
        *item51_assembly_rows(item51_preimages + debug_preimages),
        '.section .rodata.z63_raw_precapture_preimages,"a",%progbits',
        *pc_assembly_rows(pc_preimages),
        '.section .rodata.z63_wav_shutter_preimages,"a",%progbits',
        *wav_assembly_rows(wav_preimages),
        *shutter_sound_cave(out, original),
        *video_orient_cave(out, original),
        '.section .rodata.z63_c6_preimages,"a",%progbits',
        *c6_preimages_mod.assembly_rows(c6_preimages),
        '.section .rodata.z63_c24_preimages,"a",%progbits',
        *c24_preimages_mod.assembly_rows(c24_preimages),
        '.section .text.z63_port_gate,"ax",%progbits',
        *gate('port', dispatch, 'fx_z63_bootstrap_dispatch'),
        *stub_code, *menu_code, *ptp_code, *nvm_code, *pc_code, *wrappers,
        '.section .data.rel.ro.card_port_routes,"aw",%progbits', '.p2align 3',
        '.global fx_card_port_routes', 'fx_card_port_routes:',
        *route_rows, '',
    )), encoding='ascii')
    (out/'card_port_routes.h').write_text(
        f'extern const FxPortRoute fx_card_port_routes[{len(routes)}];\n', encoding='ascii')
    no_alias = ('FX_Z63_NO_CODE_ALIAS=1',) if os.environ.get('FX_Z63_NO_CODE_ALIAS') else ()
    worker_sources = tuple('src/platform/z63_c201/'+name for name in (
        'module_worker.c', 'module_session.c', 'module_stage.c', 'address_space.c',
        'exec_context.c', 'private_call.S', 'user_call.S'))
    sources = (source, 'src/card_boot_native.c', 'src/card_port_install.c',
        'src/platform/z63_c201/port.c', 'src/platform/z63_c201/menu.c', 'src/platform/z63_c201/catalog.c',
        'src/platform/z63_c201/sdk.c', 'src/platform/z63_c201/video_controls.c',
        'src/ptp.c', 'src/ptp_device_info.c', 'src/native_ptp.c',
        'src/z63_debug_protocol.c', 'src/platform/z63_c201/ptp.c',
        'src/platform/z63_c201/ptp_trampoline.S', 'src/platform/z63_c201/debug_bridge.c',
        'src/platform/z63_c201/record_session.c', 'src/platform/z63_c201/record_routes.S',
        'src/platform/z63_c201/movie_trace.c', 'src/platform/z63_c201/movie_trace_routes.S',
        'src/platform/z63_c201/nraw.c', 'src/platform/z63_c201/nraw_routes.S',
        'src/platform/z63_c201/item51.c', 'src/platform/z63_c201/menu_layout.c',
        'src/platform/z63_c201/raw_precapture.c',
        'src/platform/z63_c201/raw_precapture_routes.S',
        'src/platform/z63_c201/wav_shutter_core.c',
        'src/platform/z63_c201/wav_shutter.c',
        'src/platform/z63_c201/theme_builtin.c',
        'src/platform/z63_c201/cleanup_builtin.c',
        'src/platform/z63_c201/guide_builtin.c',
        'src/platform/z63_c201/psmerge_builtin.c',
        'src/platform/z63_c201/video_orient.c',
        'src/platform/z63_c201/sound_layout.c',
        'src/platform/z63_c201/item51_runtime.c',
        'src/platform/z63_c201/nlog_nr_runtime.c', 'src/platform/z63_c201/nlog_nr_routes.S',
        'src/platform/z63_c201/view_assist_runtime.c', 'src/platform/z63_c201/view_assist_routes.S',
        'src/platform/z63_c201/ai_models.c', 'src/platform/z63_c201/ai_menu.c',
        'src/platform/z63_c201/nefx_merge_core.c',
        'src/platform/z63_c201/pixel_shift.c',
        'src/platform/z63_c201/pixel_shift_file.c',
        'src/platform/z63_c201/pixel_shift_menu.c',
        'src/platform/z63_c201/photo_tools.c', 'src/platform/z63_c201/photo_menu.c',
        'src/platform/z63_c201/opengate.c', 'src/platform/z63_c201/opengate_routes.S',
        'src/platform/z63_c201/imenu.c',
        'src/platform/z63_c201/desqueeze.c', 'src/platform/z63_c201/desqueeze_routes.S',
        'src/platform/z63_c201/blacklevel.c',
        'src/platform/z63_c201/af_codec_gate_core.c',
        'src/platform/z63_c201/af_overlay.c',
        'src/platform/z63_c201/af_overlay_menu.c',
        'src/platform/z63_c201/preimage.c',
        *(('src/platform/z63_c201/h265_quality.c',
           'src/platform/z63_c201/h265_quality_service.c',
           'src/platform/z63_c201/h265_routes.S') if h265_quality else ()),
        'src/platform/z63_c201/prores.c',
        'src/platform/z63_c201/prores_writer.c',
        'src/platform/z63_c201/prores_writer_routes.c',
        'src/platform/z63_c201/prores_writer_routes.S',
        'src/platform/z63_c201/r3d_ne.c',
        'src/platform/z63_c201/photo_color.c',
        'src/platform/z63_c201/resources.c',
        'src/platform/z63_c201/assets/log_preload.c',
        'src/platform/z63_c201/assets/font_loader.c',
        'src/platform/z63_c201/assets/ipu_models.c',
        'src/platform/z63_c201/startup.c', 'src/platform/z63_c201/activation.c',
        'src/platform/z63_c201/module_api.c',
        'core/extension_gate/z63_extension_gate.c',
        'core/extension_gate/z63_feature_catalog.c',
        'adapters/fenestra/z63_fenestra_adapter.c',
        'src/platform/z63_c201/fenestra_gate.c',
        'src/nvm_guard.c', 'src/platform/z63_c201/data_service.c', 'src/platform/z63_c201/z63_boot_read.c',
        *worker_sources)
    port_objects = compile_pie_sources(
        out, 'port', sources,
        defines=('FX_CARD_PORT_INPUTS=1', 'FX_CARD_PORT_ATTACH=fx_z63_card_port_attach',
                 'FX_Z63_EMBEDDED=1', 'FX_PORT_HAS_PREIMAGE_CHECK=1', *no_alias,
                 *(('FX_ROUTE_SKIP=' + os.environ['FX_ROUTE_SKIP'],)
                   if os.environ.get('FX_ROUTE_SKIP') else ()),
                 *(('FX_Z63_PRO_RES_WRITER=1',) if prores_writer else ()),
                 *(('FX_Z63_OPEN_GATE_50P=1',)
                   if os.environ.get('FENESTRA_Z63_OPEN_GATE_50P') == '1' else ()),
                 *(('FX_Z63_H265_QUALITY=1',) if h265_quality else ())),
        include_dirs=(ROOT / 'core' / 'extension_gate', ROOT / 'adapters' / 'fenestra'),
        timeout=timeout)
    # The theme loader's core is built unchanged, with its own warnings allowed.
    port_objects = (*port_objects, *compile_pie_sources(
        out, 'theme', ('src/platform/z63_c201/theme_builtin_core.c',),
        include_dirs=(theme_generate(out, firmware),), timeout=timeout,
        cflags=('-Wno-error', '-Wno-conversion', '-Wno-sign-conversion', '-Wno-shadow')))
    # The card cleanup core (camera-tested in cleanup.wlm) is built unchanged too.
    port_objects = (*port_objects, *compile_pie_sources(
        out, 'cleanup', ('src/platform/z63_c201/cleanup/cleanup_core.c',), timeout=timeout,
        cflags=('-Wno-error', '-Wno-conversion', '-Wno-sign-conversion', '-Wno-shadow')))
    # The handheld guide's core (camera-tested in guide.wlm) is built unchanged too.
    port_objects = (*port_objects, *compile_pie_sources(
        out, 'guide', ('src/platform/z63_c201/guide/guide_core.c',),
        include_dirs=(ROOT/GUIDE_DIR, guide_generate(out, firmware)), timeout=timeout,
        cflags=('-Wno-error', '-Wno-conversion', '-Wno-sign-conversion', '-Wno-shadow')))
    # The tripod pixel-shift merge (psmerge/, written from docs/z63-psmerge-spec.md); integer only,
    # run only on its own task (psmerge_builtin.c). -O2: the RAW decoder and merge are the hot path.
    port_objects = (*port_objects, *compile_pie_sources(
        out, 'psmerge', tuple(f'src/platform/z63_c201/psmerge/{name}.c' for name in
                              ('psm_io', 'psm_job', 'psm_merge', 'psm_nefx', 'psm_raw', 'psm_scan',
                               'psm_util', 'fxdir')),
        include_dirs=(ROOT/'src/platform/z63_c201/psmerge',), timeout=timeout,
        cflags=('-O2', '-Wno-error', '-Wno-conversion', '-Wno-sign-conversion', '-Wno-shadow')))
    iat_source, imported_core_syms = build_port_iat_source(out, core['exports'], port_objects)
    iat_objects = compile_pie_sources(out, 'iat', (iat_source,), timeout=timeout)
    elf, pie, table = link_pie(
        out, 'port', (*port_objects, *iat_objects), 'fx_card_port_install',
        flags=(*link_flags, *worker_flags,
               '--undefined=fx_core_import_hashes', '--undefined=fx_core_iat'),
        tail_rx='__fx_z63_exec_end = ALIGN(., 4096);', timeout=timeout)
    trampoline = table['fx_z63_user_return'][0]
    trampoline_end = table['fx_z63_user_return_end'][0]
    if (trampoline & 4095 or trampoline_end - trampoline != 4096 or
        not table['__fx_z63_exec_end'][0] <= pie['rx_bytes'] or
        not trampoline_end <= table['__fx_z63_exec_end'][0]):
        raise ValueError('C2.01 EL0 return page or executable region out of bounds')
    hashes_off = table['fx_core_import_hashes'][0] if imported_core_syms else 0
    iat_off = table['fx_core_iat'][0] if imported_core_syms else 0
    reloc_bytes = b''.join(struct.pack('<I', off) for off in pie['relocs'])
    patched = bytearray(pie['image']) + bytearray(reloc_bytes)
    struct.pack_into(
        '<8I', patched, 80,
        pie['rx_bytes'], pie['rw_file_bytes'], pie['rw_mem_bytes'],
        len(pie['image']), len(pie['relocs']),
        len(imported_core_syms), hashes_off, iat_off,
    )
    port_crc = zlib.crc32(patched[16:], zlib.crc32(patched[:12])) & 0xffffffff
    struct.pack_into('<I', patched, 12, port_crc)
    image = bytes(patched)
    pointers = tuple(table[name][0] for name in entries)
    expected = (PORT_MAGIC, PORT_ABI, HEADER.size, port_crc, ident[:32], ident[32:],
                pie['rx_bytes'], pie['rw_file_bytes'], pie['rw_mem_bytes'],
                len(pie['image']), len(pie['relocs']), len(imported_core_syms), hashes_off, iat_off,
                *pointers)
    if HEADER.unpack_from(image) != expected or any(
            pc % 4 or not HEADER.size <= pc <= pie['rx_bytes'] - 4 for pc in pointers):
        raise ValueError('invalid C2.01 Port entry table')
    for name in PROFILES:
        pc, size, kind = table[name]
        if kind.upper() not in ('R', 'D') or pc % 8 or not size or pc + size > pie['rx_bytes']:
            raise ValueError('invalid read-only Port profile '+name)
    card = out/'FENESTRA'
    port = card/'PORTS'/(port_target_tag(TARGET, profile['sha256'])+'.BIN')
    port.parent.mkdir(parents=True)
    (card/'BOOT.BIN').write_bytes(payload)
    port.write_bytes(image)
    result = dict(target=TARGET, status='setup-diagnostics-candidate',
                  firmware_tag=firmware_tag(profile['sha256']), port_abi=PORT_ABI, pie=True,
                  core_sha256=core['core_sha256'], core_abi_sha256=core['core_abi_sha256'],
                  boot_sha256=sha(payload), boot_file='FENESTRA/BOOT.BIN',
                  application_sha256=profile['sha256'],
                  port_sha256=sha(image), port_crc32=port_crc, port_bytes=len(image),
                  port_rx_bytes=pie['rx_bytes'], port_rw_file_bytes=pie['rw_file_bytes'],
                  port_rw_mem_bytes=pie['rw_mem_bytes'], port_total_mem_bytes=pie['total_mem_bytes'],
                  port_reloc_count=len(pie['relocs']), port_core_imports=len(imported_core_syms),
                  port_capacity=PIE_MAX_BYTES, port_file=port.relative_to(out).as_posix(),
                  routes=len(routes), veneer_island_bytes=len(routes) * 24,
                  ptp_hook_version=1, ptp_capabilities=515,
                  ptp_preimages=ptp_report,
                  safe_format_protection=False, nvm_persistence_guard=True,
                  nvm_virtual_persistence=False, module_activation=False, runtime_verified=False)
    result["debug_preimages"] = debug_report
    (out/'build.json').write_text(json.dumps(result, indent=2)+'\n', encoding='ascii')
    return result
