/* mapper.c - see mapper.h. Register behavior follows the published descriptions of each
 * cartridge and was checked against Altirra's cartridge emulation. */
#include "mapper.h"

static void update(cart_mapper_t *m) {
    uint32_t mask = m->size - 1;
    m->lo = m->hi = CART_WINDOW_OFF;
    if (m->off) return;
    switch (m->type) {
    case CART_MAP_STD_8K:
        m->hi = 0;
        break;
    case CART_MAP_STD_16K:
        m->lo = 0;
        m->hi = 0x2000;
        break;
    case CART_MAP_MAXFLASH_128K:
    case CART_MAP_MAXFLASH_1M:
    case CART_MAP_MAXFLASH_1M_BANK0:
    case CART_MAP_DIAMOND_64K:
    case CART_MAP_EXPRESS_64K:
        m->hi = ((uint32_t)m->reg << 13) & mask;
        break;
    case CART_MAP_XEGS:
    case CART_MAP_XEGS_SWITCHABLE:
        m->lo = ((uint32_t)m->reg << 13) & mask;
        m->hi = m->size - 0x2000;
        break;
    case CART_MAP_MEGACART:
        m->lo = ((uint32_t)m->reg << 14) & mask;
        m->hi = m->lo + 0x2000;
        break;
    case CART_MAP_SIC: {
        uint32_t base = ((uint32_t)(m->reg & 0x1F) << 14) & mask;
        if (m->reg & 0x20) m->lo = base;
        if (!(m->reg & 0x40)) m->hi = base + 0x2000;
        break;
    }
    default:
        break;
    }
}

void cart_mapper_init(cart_mapper_t *m, cart_map_type_t type, uint32_t size) {
    m->type = type;
    m->size = size ? size : 0x2000;
    m->off = type == CART_MAP_NONE;
    m->reg = 0;
    if (type == CART_MAP_MAXFLASH_1M) m->reg = 127;     /* the original board starts in its last bank */
    update(m);
}

bool cart_mapper_cctl(cart_mapper_t *m, uint8_t addr, uint8_t *data, bool write) {
    switch (m->type) {
    case CART_MAP_MAXFLASH_128K:            /* the address alone selects; reads count too */
        if (addr < 0x10) { m->reg = addr & 0x0F; m->off = false; }
        else if (addr < 0x20) m->off = true;
        else break;
        update(m);
        break;
    case CART_MAP_MAXFLASH_1M:
    case CART_MAP_MAXFLASH_1M_BANK0:
        if (addr & 0x80) m->off = true;
        else { m->reg = addr & 0x7F; m->off = false; }
        update(m);
        break;
    case CART_MAP_DIAMOND_64K:              /* writes only; the address selects, counting down */
    case CART_MAP_EXPRESS_64K:
        if (!write || (addr & 0xF0) != (m->type == CART_MAP_DIAMOND_64K ? 0xD0 : 0x70)) break;
        if (addr & 0x08) m->off = true;
        else { m->reg = ~addr & 0x07; m->off = false; }
        update(m);
        break;
    case CART_MAP_XEGS:
        if (write) { m->reg = *data; update(m); }
        break;
    case CART_MAP_XEGS_SWITCHABLE:
    case CART_MAP_MEGACART:
        if (write) { m->reg = *data & 0x7F; m->off = (*data & 0x80) != 0; update(m); }
        break;
    case CART_MAP_SIC:
        if (addr >= 0x20) break;
        if (write) { m->reg = *data; update(m); }
        else { *data = m->reg; return true; }
        break;
    default:
        break;
    }
    return false;
}

const char *cart_mapper_name(cart_map_type_t type) {
    static const char *const names[CART_MAP_COUNT] = {
        "empty", "8K", "16K", "MaxFlash 128K", "MaxFlash 1M", "XEGS", "switchable XEGS", "MegaCart", "SIC!",
        "MaxFlash 1M (bank 0)", "Diamond 64K", "Express 64K",
    };
    return type < CART_MAP_COUNT ? names[type] : "?";
}
