/* SPDX-License-Identifier: MIT
 * Azur rendering pipeline, Lephe' and the Planete Casio community.
 * Derived from azur/src/gint/render.c, commit 70e92c47f5d35c6d6b1a0dde73c8346966b8d7a6.
 * The upstream 32-bit packed command index, bump allocator, quicksort,
 * shader registration and dispatch are retained; gint's display backend,
 * fixed XYRAM pointer and mutable fragment shaders are replaced.
 */
#include "azrp.h"
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
static uint16_t fragment_storage[CC_W * CC_FRAG] __attribute__((aligned(32)));
uint16_t *azrp_frag = fragment_storage;
int azrp_width = CC_W, azrp_height = CC_H, azrp_frag_height = CC_FRAG;
int azrp_frag_count = AZRP_FRAGS;
int azrp_fragment, azrp_left, azrp_right;
int azrp_damage[AZRP_FRAGS][2];
/* Shader program information. */
typedef struct {
    /* Rendering function. */
    azrp_shader_t *shader;
    /* Uniform parameter. */
    void *uniform;
    /* Configuration function (in response to scale, base offset, etc). */
    azrp_shader_configure_t *configure;

} shader_info_t;

/* Array of shader programs. */
static shader_info_t shaders[AZRP_MAX_SHADERS] = { 0 };

/* Next free index in the shader program array. */
static u16 shaders_next = 0;

//=== Command queue ==========================================================//
// TODO: Azur command queue: Explore index pre-split by fragment, no sorting

/* Command index; each element is a command defined by
   - Bits 31..16:  Fragment number
   - Bits 15..00:  Offset into command data buffer (bytes)
   This is chosen so that rendering order is the normal order of integers. */
struct azrp_cmdq_index { u32 *buf; int capacity; int cursor; };
static struct azrp_cmdq_index azrp_cmdq_index = { 0 };

/* Command data buffer; this is an untyped concatenation of command bytes,
   referenced by offset in the queue index. It functions as a bump allocator,
   shared for all fragments and shaders. */
struct azrp_cmdq_data { u8 *buf; int capacity; int cursor; };
static struct azrp_cmdq_data azrp_cmdq_data = { 0 };

// TODO: azrp_cmdq_setup: absolute 64 kB data limit due to encoding of index!
bool azrp_cmdq_setup(int index_capacity, int data_capacity)
{
    struct azrp_cmdq_index *i = &azrp_cmdq_index;
    struct azrp_cmdq_data *d = &azrp_cmdq_data;
    bool ok = true;

    if(data_capacity > 0x10000)
        return false;

    if(index_capacity != i->capacity) {
        free(i->buf);
        i->buf = malloc(index_capacity * sizeof *i->buf);
        i->capacity = i->buf ? index_capacity : 0;
        i->cursor = 0;
        ok &= i->buf != NULL;
    }
    if(data_capacity != d->capacity) {
        free(d->buf);
        d->buf = malloc(data_capacity);
        d->capacity = d->buf ? data_capacity : 0;
        d->cursor = 0;
        ok &= d->buf != NULL;
    }

    return ok;
}

#if 0
/* Free the command queue. */
void azrp_cmdq_destroy(void)
{
    free(azrp_cmdq_index.buf);
    memset(&azrp_cmdq_index, 0, sizeof azrp_cmdq_index);

    free(azrp_cmdq_data.buf);
    memset(&azrp_cmdq_data, 0, sizeof azrp_cmdq_data);
}
#endif

/* Custom quick-sort implementation for the command index. */
static void azrp_cmdq_sort_index_aux(u32 *index, int low, int high)
{
    if(low >= high)
        return;

    u32 pivot = index[(low + high) >> 1];
    int i = low - 1;
    int j = high + 1;

    while(1) {
        do i++;
        while(index[i] < pivot);

        do j--;
        while(index[j] > pivot);

        if(i >= j)
            break;

        u32 tmp = index[i];
        index[i] = index[j];
        index[j] = tmp;
    }

    azrp_cmdq_sort_index_aux(index, low, j);
    azrp_cmdq_sort_index_aux(index, j+1, high);
}
static inline void azrp_cmdq_sort_index(void)
{
    struct azrp_cmdq_index *i = &azrp_cmdq_index;
    return azrp_cmdq_sort_index_aux(i->buf, 0, i->cursor - 1);
}

/* Allocate a command from the data buffer. */
void *azrp_cmdq_alloc(size_t size, int *extra, int count)
{
    struct azrp_cmdq_index *i = &azrp_cmdq_index;
    struct azrp_cmdq_data *d = &azrp_cmdq_data;
    (void)count;
    *extra = d->capacity - d->cursor - (int)size;

    if(*extra < 0) {
        /* If queue is not setup, auto-allocate with the defaults and retry */
        if(!i->buf && !i->capacity && !d->buf && !d->capacity &&
            azrp_cmdq_setup(AZRP_CMDQ_DEFAULT_INDEX_SIZE,
                            AZRP_CMDQ_DEFAULT_DATA_SIZE))
            return azrp_cmdq_alloc(size, extra, count);
        return NULL;
    }

    return d->buf + d->cursor;
}

bool azrp_cmdq_finalize(void const *command, int size)
{
    struct azrp_cmdq_data *d = &azrp_cmdq_data;
    size = (size + 3) & -4;
    (void)command;

    if(d->cursor + size > d->capacity)
        return false;

    d->cursor += size;
    return true;
}

bool azrp_cmdq_queue(void const *command, int fragment, int count)
{
    struct azrp_cmdq_index *i = &azrp_cmdq_index;
    if(count <= 0 || fragment < 0 || fragment + count > AZRP_FRAGS ||
        i->cursor + count > i->capacity)
        return false;

    int offset = (u8 *)command - azrp_cmdq_data.buf;

    do {
        i->buf[i->cursor++] = (fragment << 16) | offset;
        fragment++;
    }
    while(--count > 0);

    return true;
}

void *azrp_cmdq_command(size_t size, int fragment, int count)
{
    int extra;
    struct azrp_cmdq_index *i = &azrp_cmdq_index;
    struct azrp_cmdq_data *d = &azrp_cmdq_data;
    void *cmd = azrp_cmdq_alloc(size, &extra, count);
    /* Never publish an incomplete frame on queue overflow. */
    if (!cmd || count <= 0 || fragment < 0 ||
        fragment + count > AZRP_FRAGS ||
        i->cursor + count > i->capacity ||
        d->cursor + ((size + 3) & ~3u) > (size_t)d->capacity)
        return NULL;
    if (!azrp_cmdq_finalize(cmd, size) || !azrp_cmdq_queue(cmd, fragment, count))
        return NULL;
    return cmd;
}


void azrp_clear_commands(void)
{
    azrp_cmdq_index.cursor = 0;
    azrp_cmdq_data.cursor = 0;
}
void azrp_sort_commands(void)
{
    azrp_cmdq_sort_index();
}
int azrp_register_shader(azrp_shader_t *program,
    azrp_shader_configure_t *configure)
{
    int id = shaders_next;
    if(id >= AZRP_MAX_SHADERS)
        return -1;

    shader_info_t *info = &shaders[id];
    info->shader = program;
    info->uniform = NULL;
    info->configure = configure;
    shaders_next++;

    return id;
}

void azrp_set_uniforms(int shader_id, void *uniforms)
{
    if((unsigned int)shader_id >= AZRP_MAX_SHADERS)
        return;
    shaders[shader_id].uniform = uniforms;
}


/* Commands are immutable, so untouched fragments can be skipped entirely.
 * Each dirty strip is packed to its own horizontal window (no full FB).
 */
int azrp_render_fragments(int (*present)(int,int,int,int,const uint16_t *))
{
    unsigned i = 0, n = azrp_cmdq_index.cursor;
    azrp_sort_commands();
    for (int frag = 0; frag < azrp_frag_count; frag++) {
        unsigned begin = i;
        while (i < n && (azrp_cmdq_index.buf[i] >> 16) == (unsigned)frag)
            i++;
        if (azrp_damage[frag][0] >= azrp_damage[frag][1])
            continue;
        azrp_fragment = frag;
        azrp_left = azrp_damage[frag][0];
        azrp_right = azrp_damage[frag][1];
        if (begin == i)
            return -1;
        for (unsigned j = begin; j < i; j++) {
            u8 *data = azrp_cmdq_data.buf + (azrp_cmdq_index.buf[j] & 0xffff);
            if (data[0] >= shaders_next || !shaders[data[0]].shader)
                return -1;
            shaders[data[0]].shader(shaders[data[0]].uniform, data, azrp_frag);
        }
        if (present(azrp_left, frag * CC_FRAG, azrp_right - azrp_left,
                    CC_FRAG, azrp_frag))
            return -1;
    }
    return 0;
}
