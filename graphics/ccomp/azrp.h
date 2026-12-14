/* SPDX-License-Identifier: MIT */
#ifndef CCOMP_AZRP_H
#define CCOMP_AZRP_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ccomp_abi.h"
typedef void azrp_shader_t(void *, void *, void *);
typedef void azrp_shader_configure_t(void);
#define AZRP_MAX_SHADERS 32
#define AZRP_CMDQ_DEFAULT_INDEX_SIZE 1024
#define AZRP_CMDQ_DEFAULT_DATA_SIZE 32768
#define AZRP_FRAGS (CC_H / CC_FRAG)
extern uint16_t *azrp_frag;
extern int azrp_width, azrp_height, azrp_frag_height, azrp_frag_count;
extern int azrp_fragment, azrp_left, azrp_right;
extern int azrp_damage[AZRP_FRAGS][2];
bool azrp_cmdq_setup(int, int);
void *azrp_cmdq_alloc(size_t, int *, int);
bool azrp_cmdq_finalize(const void *, int);
bool azrp_cmdq_queue(const void *, int, int);
void *azrp_cmdq_command(size_t, int, int);
void azrp_clear_commands(void);
void azrp_sort_commands(void);
int azrp_register_shader(azrp_shader_t *, azrp_shader_configure_t *);
void azrp_set_uniforms(int, void *);
int azrp_render_fragments(int (*present)(int x,int y,int w,int h,const uint16_t *));
#endif
