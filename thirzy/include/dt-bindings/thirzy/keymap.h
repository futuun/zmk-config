/*
 * For the lists in the keymap's layers (thirzy,keymap).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

/* A key without a value of its own */
#define KEY_UNSET 0xffff

/* _ in the keymap. Not in C, where it would end up in Zephyr's own macros */
#ifdef __DTS__
#define _ KEY_UNSET
#endif
