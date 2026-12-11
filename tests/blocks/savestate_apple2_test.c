/* savestate_apple2_test.c - the save state proof (savestate_proof.h) on an Apple II Plus with a
 * Disk II card in slot 6 and a Disk II drive on its DRIVE 1 header, booting DOS 3.3 from a real
 * System Master image, the board's video cabled to an NTSC monitor. The state is saved while
 * the drive is reading. The image is read from A800HW_A2_DISK (default the research copy); the
 * ROMs as tests/blocks/apple2_test_roms.h finds them. */
#include "savestate_proof.h"

#include "blocks/apple2/apple2.h"
#include "blocks/disk2_card/disk2_card.h"
#include "blocks/disk2_drive/disk2_drive.h"
#include "blocks/monitor/monitor.h"
#include "apple2_test_roms.h"

static block_t *find(graph_t *g, const char *type) {
    for (int i = 0; i < g->nblocks; i++) if (!strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    return NULL;
}

static block_t *make(void *ctx, const char *type, const char *name, char *why, size_t len) {
    graph_t *g = ctx;
    for (int i = 0; i < g->nblocks; i++)
        if (!strcmp(g->blocks[i]->name, name) && !strcmp(g->blocks[i]->cls->type, type)) return g->blocks[i];
    if (!strcmp(type, "apple2plus")) return APPLE2_BLOCK.create();
    if (!strcmp(type, "disk2-card")) return DISK2_CARD_BLOCK.create();
    if (!strcmp(type, "disk2-drive")) return DISK2_DRIVE_BLOCK.create();
    if (!strcmp(type, "tv")) return MONITOR_BLOCK.create();
    snprintf(why, len, "no %s on this bench", type);
    return NULL;
}

static bool build(graph_t *g) {
    const char *disk = getenv("A800HW_A2_DISK") && *getenv("A800HW_A2_DISK")
        ? getenv("A800HW_A2_DISK")
        : "/home/user/dev/research/references/apple2/disks/DOS_3.3_System_Master_16_Sector_Version_Apple_1980.dsk";
    char msg[300];
    block_t *a2 = APPLE2_BLOCK.create(), *card = DISK2_CARD_BLOCK.create(), *drive = DISK2_DRIVE_BLOCK.create();
    block_t *tv = monitor_create(TV_STD_NTSC);
    a2_test_board_roms(a2);
    a2_test_card_proms(card);
    snprintf(tv->name, sizeof tv->name, "TV 1");
    graph_add(g, a2);
    graph_add(g, card);
    graph_add(g, drive);
    graph_add(g, tv);
    if (!graph_link(g, block_port(a2, "SLOT 6"), block_port(card, "SLOT")) ||
        !graph_link(g, block_port(card, "DRIVE 1"), block_port(drive, "CABLE")))
        return false;
    monitor_tv(tv)->input = TV_IN_MONITOR;
    if (!graph_link(g, &a2->ports[APPLE2_PORT_VIDEO], block_port(tv, "VIDEO IN"))) return false;
    if (!disk2_drive_insert_file(drive, disk, msg, sizeof msg)) { printf("%s\n", msg); return false; }
    apple2_power_on(a2);
    return true;
}

static bool powered = true;

static void frame(graph_t *g) {
    block_t *tv = find(g, "tv");
    if (powered) apple2_run(find(g, "apple2plus"), APPLE2_FRAME_CYCLES);
    if (!powered || !monitor_run(tv, 0, 0)) monitor_run_dead(tv, APPLE2_FRAME_CYCLES / APPLE2_CPU_HZ);
}

static uint32_t pc(graph_t *g) {
    char regs[80];
    apple2_cpu_regs(find(g, "apple2plus"), regs, sizeof regs);
    return (uint32_t)strtoul(regs + 3, NULL, 16);
}

static uint64_t picture(graph_t *g) {
    block_t *tv = find(g, "tv");
    return proof_fnv(monitor_image(tv), (size_t)TV_W * monitor_rows(tv) * 4);
}

/* the Apple's power switch: off, the board stops; on, it starts from power-on */
static void power(graph_t *g, bool on) {
    powered = on;
    if (on) apple2_power_on(find(g, "apple2plus"));
}

int main(int argc, char **argv) {
    static const proof_machine_t pm = {
        .name = "apple2-disk2", .n = 120, .m = 60, .build = build, .make = make, .frame = frame, .pc = pc,
        .picture = picture, .power = power };
    return proof_main(&pm, argc, argv);
}
