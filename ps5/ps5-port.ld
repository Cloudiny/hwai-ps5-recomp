/*
 * ps5-switch-recomp-template — PS5 PIE linker script for PPSA99299.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

INCLUDE ps5-pie.ld

SECTIONS {
    totk_ovr : {
        PROVIDE_HIDDEN(__start_totk_ovr = .);
        KEEP(*(totk_ovr .totk_ovr))
        PROVIDE_HIDDEN(__stop_totk_ovr = .);
    } : data

    totk_obs : {
        PROVIDE_HIDDEN(__start_totk_obs = .);
        KEEP(*(totk_obs .totk_obs))
        PROVIDE_HIDDEN(__stop_totk_obs = .);
    } : data
} INSERT AFTER .data;

PROVIDE(__eh_frame_start = ADDR(.eh_frame));
PROVIDE(__eh_frame_end = ADDR(.eh_frame) + SIZEOF(.eh_frame));
PROVIDE(__eh_frame_hdr_start = ADDR(.eh_frame_hdr));
PROVIDE(__eh_frame_hdr_end = ADDR(.eh_frame_hdr) + SIZEOF(.eh_frame_hdr));
PROVIDE(__port_guest_va_limit = 0x8000000000);
