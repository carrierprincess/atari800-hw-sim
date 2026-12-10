/* vbxe_fpga.h - the VBXE 2.1 FPGA (rtl/vbxe_top.v) as a chip: pin levels in, pin levels out, one
 * call per edge of its 14 MHz clock. Nothing but the pins of the real part crosses this interface;
 * the SRAM, the DACs and the clock are the host's own parts. */
#ifndef VBXE_FPGA_H
#define VBXE_FPGA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vbxe_fpga vbxe_fpga_t;

/* Levels on the input pins and on the two buses as the rest of the board holds them. */
typedef struct {
    uint16_t a;
    uint8_t  d;             /* Atari data bus */
    uint8_t  rd;            /* SRAM data bus */
    uint8_t  an;
    uint8_t  rw, phi0, phi2, rdy, halt_n, ref_n, rst_n, csd_n, cfgdis, casinh_n;
} vbxe_fpga_in_t;

/* What the FPGA drives. A bus is driven only while its _oe is set; /IRQ and /EXTSEL are open
 * drain: pulled low while the flag is set, released otherwise. */
typedef struct {
    uint8_t  d, d_oe;
    uint8_t  rd, rd_oe;
    uint32_t ra;
    uint8_t  roe_n, rwe_n, rcs_n;
    uint8_t  irq_low, extsel_low;
    uint8_t  red, grn, blu;     /* 7 bits each, to the DAC resistors */
    uint8_t  led1;
} vbxe_fpga_out_t;

/* A configured FPGA. pal_dir holds pal0_r.hex, pal0_g.hex and pal0_b.hex, the power-up palette
 * that is part of the configuration image. NULL when it cannot be read. */
vbxe_fpga_t *vbxe_fpga_new(const char *pal_dir);
void vbxe_fpga_free(vbxe_fpga_t *f);

/* The clock pin has gone to `level` with the other pins as in `in`. */
void vbxe_fpga_clock(vbxe_fpga_t *f, int level, const vbxe_fpga_in_t *in, vbxe_fpga_out_t *out);

#ifdef __cplusplus
}
#endif

#endif
