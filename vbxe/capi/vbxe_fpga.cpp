// vbxe_fpga.cpp - see vbxe_fpga.h. Built against the Verilated rtl/vbxe_top.v (Vvbxe_top, with
// --pins-inout-enables and vbxe_fpga.vlt).
#include "vbxe_fpga.h"

#include <cstdio>
#include <string>

#include "Vvbxe_top.h"
#include "Vvbxe_top___024root.h"

struct vbxe_fpga {
    Vvbxe_top t;
};

template <class M>
static bool load_hex(const std::string &path, M &mem) {
    FILE *fp = std::fopen(path.c_str(), "r");
    if (!fp) return false;
    unsigned v;
    int n = 0;
    while (n < 256 && std::fscanf(fp, "%x", &v) == 1) mem[n++] = (uint8_t)(v & 0x7F);
    std::fclose(fp);
    return n == 256;
}

vbxe_fpga_t *vbxe_fpga_new(const char *pal_dir) {
    vbxe_fpga *f = new vbxe_fpga;
    f->t.clk14 = 0;
    f->t.eval();
    auto *r = f->t.rootp;
    std::string d = pal_dir ? pal_dir : ".";
    bool ok = load_hex(d + "/pal0_r.hex", r->vbxe_top__DOT__u_core__DOT__u_pal__DOT__pr) &&
              load_hex(d + "/pal0_g.hex", r->vbxe_top__DOT__u_core__DOT__u_pal__DOT__pg) &&
              load_hex(d + "/pal0_b.hex", r->vbxe_top__DOT__u_core__DOT__u_pal__DOT__pb);
    if (!ok) { delete f; return nullptr; }
    return f;
}

void vbxe_fpga_free(vbxe_fpga_t *f) { delete f; }

void vbxe_fpga_clock(vbxe_fpga_t *f, int level, const vbxe_fpga_in_t *in, vbxe_fpga_out_t *out) {
    Vvbxe_top &t = f->t;
    t.a = in->a; t.d = in->d; t.rd = in->rd; t.an = in->an;
    t.rw = in->rw; t.phi0 = in->phi0; t.phi2 = in->phi2; t.rdy = in->rdy;
    t.halt_n = in->halt_n; t.ref_n = in->ref_n; t.rst_n = in->rst_n;
    t.csd_n = in->csd_n; t.cfgdis = in->cfgdis; t.casinh_n = in->casinh_n;
    t.clk14 = level ? 1 : 0;
    t.eval();
    out->d = t.d__out; out->d_oe = t.d__en ? 1 : 0;
    out->rd = t.rd__out; out->rd_oe = t.rd__en ? 1 : 0;
    out->ra = t.ra;
    out->roe_n = t.roe_n; out->rwe_n = t.rwe_n; out->rcs_n = t.rcs_n;
    out->irq_low = f->t.rootp->vbxe_top__DOT__irq ? 1 : 0;
    out->extsel_low = f->t.rootp->vbxe_top__DOT__extsel ? 1 : 0;
    out->red = t.red; out->grn = t.grn; out->blu = t.blu;
    out->led1 = t.led1;
}
