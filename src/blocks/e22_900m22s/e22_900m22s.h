/* e22_900m22s.h - the Ebyte E22-900M22S LoRa module (a Semtech SX1262 with a TCXO and an RF
 * switch) as a chip block.
 *
 * Pads, as the module numbers them (Ebyte E22-900M22S user manual, pin definitions):
 *    1-5 GND     6 RXEN     7 TXEN     8 DIO2     9 VCC    10-12 GND   13 DIO1   14 BUSY
 *   15 NRST     16 MISO    17 MOSI    18 SCK     19 NSS    20 GND      21 ANT    22 GND
 *
 * Ports:
 *   "PINS"  a wire port, family "pins-e22-900m22s", one pin per pad. E22_PIN_LIST names them.
 *           Pad 21 (ANT) carries nothing here: its radio frequency is the second port.
 *   "ANT"   a port of family "rf-coax-subghz" (links/rf_coax.h): the RF on pad 21. The board
 *           copies it to and from its antenna jack. The block puts its transmissions in the
 *           end's tx[] and listens to its rx[]. Both of its pins are left undriven: the SX1262's
 *           RF path is AC coupled, so no DC is put on the antenna.
 *
 * The chip is modeled at the command level of the SX1262 data sheet (Semtech DS_SX1261-2,
 * rev 2.1, December 2021; sections are cited as "DS 13.1.4"), so firmware drives it as it drives
 * the real part: SPI mode 0 framed by NSS (DS 8.2), BUSY high while a command runs (DS 8.3.1),
 * the status byte (DS 13.5.1), IRQ flags routed to DIO1 and DIO2 by the masks (DS 13.3), the
 * 256 byte data buffer (DS 7), and the commands of DS 11.
 *
 * Time: the block keeps its own time and is stepped by its board, E22_STEP_PS at a time (1 us).
 * Its settle hook takes SPI and pin changes with no time passing; its step hook runs what takes
 * time: BUSY periods, the end of a transmission after its airtime, receive timeouts, receptions.
 * Event times are kept to the picosecond and acted on at the first step that reaches them.
 *
 * The rules the model follows. Where the data sheet gives a figure, it is used and cited; where
 * it does not, the rule chosen is marked "(chosen)".
 *
 * Supply and reset
 *   - The module works only while VCC (pad 9) is held high at S_STRONG or more and at least one
 *     GND pad is held low at S_STRONG or more. Otherwise every pad and the ANT port let go, and
 *     all state is lost, as with the supply removed.
 *   - NRST low holds the chip in reset (DS 8.1, Table 8-3 "Reset" row: DIO1/DIO2 pulled down,
 *     BUSY pulled up, MISO high impedance). The data sheet asks for about 100 us low; the model
 *     resets on any low level (chosen). NRST has the chip's internal pull-up: an undriven NRST
 *     reads high.
 *   - After power-up or reset the chip runs its start-up and calibration with BUSY high for
 *     3.5 ms (DS Table 8-2, cold start; DS 13.1.12, full calibration 3.5 ms), then enters
 *     STDBY_RC with every setting at its reset value.
 *   - The E22's 32 MHz reference is a TCXO powered from the SX1262's DIO3 (DIO3 is not brought
 *     out). So XOSC_START_ERR is set at power-up and after a cold wake (DS 13.3.6), and until
 *     SetDIO3AsTcxoCtrl has been sent the chip has no 32 MHz clock: a command that needs it
 *     (SetStandby(STDBY_XOSC), SetFs, SetTx, SetRx, SetCad) sets XOSC_START_ERR, leaves the chip in
 *     STDBY_RC and reports "failure to execute" (chosen; DS Table 13-76 note 4), and Calibrate and
 *     CalibrateImage set the error bit of each block they were asked to calibrate (chosen;
 *     DS 9.2.1 says the calibration fails). The TCXO's start delay from SetDIO3AsTcxoCtrl is added
 *     to every switch out of a mode where the oscillator is off.
 *
 * SPI and BUSY
 *   - CPOL 0, CPHA 0, MSB first: MOSI is sampled on the rising edge of SCK, MISO changes on the
 *     falling edge and after NSS falls; MISO is high impedance while NSS is high (DS 8.2).
 *   - Every byte the chip returns that the command's table does not give as data is the status
 *     byte, byte 0 included (DS Table 10-1 calls byte 0 RFU; chosen).
 *   - A command runs when NSS rises. Write commands raise BUSY at once (the data sheet allows up
 *     to 600 ns) and read commands leave it low (DS 8.3.1). BUSY falls after the switching time of
 *     DS Table 8-2 for a change of mode; after 3.5 ms for Calibrate and CalibrateImage (the only
 *     figure DS 13.1.12 gives; chosen for CalibrateImage); after 5 us for any other write command
 *     (the data sheet gives no figure; chosen). Table 8-2 has no row for leaving TX or for RX to
 *     RX; the model uses the FS row for those (chosen).
 *   - A frame begun while BUSY is high, or while the chip sleeps, is not taken as a command
 *     (chosen; DS 8.3.1 says the host must wait); MISO gives the status byte.
 *   - A command with fewer parameter bytes than its table, an unknown opcode, or a value outside
 *     its table (an SF, a bandwidth, a coding rate, a fallback mode) reports "command processing
 *     error" and changes nothing (DS Table 13-76 note 3). A command that cannot be carried out in
 *     the present mode (SetSleep outside standby, SetPacketType or Calibrate outside STDBY_RC,
 *     SetCad or a transmission in a packet type other than LoRa) reports "failure to execute"
 *     (DS Table 13-76 note 4). The command status field keeps its value until the next command
 *     changes it or an event sets it: RxDone gives "data available", TxDone "TX done".
 *   - The LoRa settings have no reset values in the data sheet, so SetTx, SetRx and SetCad fail
 *     ("failure to execute") until SetModulationParams has been given in LoRa (chosen).
 *   - Not modeled, answered with "failure to execute": SetRxDutyCycle, SetTxContinuousWave,
 *     SetTxInfinitePreamble, and transmitting or receiving GFSK or LR-FHSS (the RF port carries
 *     LoRa transmissions only).
 *
 * Sleep
 *   - SetSleep works from STDBY_RC or STDBY_XOSC; BUSY is held high by the pull-up for the whole
 *     sleep and the data buffer is cleared (DS 7.4, 9.3, 13.1.1). A falling edge on NSS wakes the
 *     chip; it is ready after 340 us (warm start) or 3500 us (cold start; DS Table 8-2). A cold
 *     start loses every setting; a warm start keeps them, except the Rx gain register 0x08AC
 *     unless it was put in the retention list (DS 9.6). The RTC wake-up is not modeled.
 *
 * Registers
 *   - 64 KiB of plain memory with the reset values of DS Table 12-1. These act:
 *     0x0740/0x0741 the LoRa sync word, sent in each transmission and compared on reception;
 *     0x08E7 OCP, in 2.5 mA steps, set to 0x38 (140 mA) by SetPaConfig with deviceSel 0 and to
 *     0x18 by deviceSel 1 (DS 5.1, Table 5-2); 0x08AC the Rx gain (below); 0x0736 IQ polarity
 *     setup, stored only: DS 15.4 says some long packets with inverted IQ are lost when bit 2 is
 *     left set, but gives no figure, so the model loses none for it. The random number
 *     registers 0x0819-0x081C are plain memory (no source of randomness is modeled).
 *
 * Transmit power (DS 13.1.14, 13.4.4)
 *   - Until SetPaConfig chooses the high power PA (deviceSel 0) the low power PA is selected
 *     (DS 13.4.4: "by default low power PA and +14 dBm"); its range is -17 to +14 dBm.
 *   - The high power PA's range is -9 to +22 dBm. Its ceiling follows hpMax by DS Table 13-21
 *     (7: +22, 5: +20, 3: +17, 2: +14 dBm), straight between those points and 3 dB per step below
 *     2 (chosen). paDutyCycle is stored only. The module's ceiling is +22 dBm.
 *   - OCP: the high power PA's current at each power is DS Table 3-6 (SX1262, +22 dBm match:
 *     14 dBm 90 mA, 17 dBm 95 mA, 20 dBm 102 mA, 22 dBm 118 mA, straight between). When the OCP
 *     limit is below the current a power needs, the power falls to what the limit allows; below
 *     90 mA the power goes as the square of the current (chosen). The low power PA's currents
 *     (DS Table 3-6) are below the 60 mA reset limit, so no limit is applied to it.
 *
 * The RF switch (Ebyte E22-900M22S manual)
 *   - The module radiates only while TXEN is high and hears only while RXEN is high. With
 *     SetDIO2AsRfSwitchCtrl on, DIO2 is high in TX mode and low in every other mode (DS 13.3.5);
 *     the board wires DIO2 to TXEN. Both switches are taken as ideal: no insertion loss, and both
 *     paths open if both pins are high (chosen; the manual gives no figures).
 *
 * Transmit
 *   - SetTx in LoRa: BUSY falls when the PA has ramped and the preamble starts (DS 8.3.1); that
 *     moment is the burst's start, and start + time on air its end. If TXEN is high at the start
 *     the burst goes into the ANT end's tx[]; if TXEN falls during the burst, it is taken out
 *     there and then (cut off). A burst that was not connected at its start never radiates. The
 *     chip itself does not know: TxDone still comes at the end (DS 13.1.4), and the chip goes to
 *     the fallback mode (DS 13.1.15). A SetTx timeout that ends first gives Timeout, cuts the
 *     burst, and returns to STDBY_RC.
 *   - The burst carries: frequency (SetRfFrequency, Fxtal 32 MHz / 2^25 steps, DS 13.4.1), SF, BW,
 *     CR, LDRO (SetModulationParams), preamble, header type, CRC, IQ (SetPacketParams), the sync
 *     registers as they stand, the power above, the payload from the TX base address (wrapping
 *     at 256, DS 7.3), and an id made from the block's address and a transmission counter.
 *   - Time on air: DS 6.1.4, with Tsym = 2^SF / BW and BW the exact value (32 MHz derived).
 *
 * Receive (LoRa)
 *   - The receiver listens from the moment BUSY falls after SetRx (or after the previous
 *     reception ends, in continuous mode) while RXEN is high; RXEN going low stops it, and it
 *     listens again from the moment RXEN rises.
 *   - It locks onto a burst in the ANT end's rx[] only if all of these hold:
 *       * the burst began at or after the moment the receiver began listening, so the preamble
 *         was caught;
 *       * its frequency is within DS Table 3-8 FERR_L of the receiver's: +-25% of BW, and no more
 *         than 50 ppm at SF12, 100 ppm at SF11, 200 ppm at SF10 (outside that it is not heard;
 *         chosen, the table says only that inside it there is no loss of sensitivity);
 *       * SF, BW and IQ polarity are the receiver's, and the two sync word registers match;
 *       * its power is at or above the sensitivity below.
 *     When several qualify, the earliest start wins. While locked the receiver takes no other
 *     burst (chosen).
 *   - Sensitivity: DS Table 3-8 (Rx boosted gain): BW 10.4 kHz SF7 -134 / SF12 -148; 125 kHz
 *     -124 / -137; 250 kHz -121 / -134; 500 kHz -117 / -129 dBm. Between SF7 and SF12 the model
 *     goes in a straight line between the table's points; SF5 and SF6 are 5 and 2.5 dB above SF7,
 *     following the demodulator SNR of DS Table 6-1. A bandwidth the table lacks takes the nearest
 *     one it has, moved by 10 log10 of the bandwidth ratio (the noise in the band; chosen). With
 *     the Rx gain register 0x08AC not at 0x96 (power saving gain, the reset value) sensitivity is
 *     4 dB worse: Table 3-8 gives -133 against -137 dBm at 125 kHz SF12 (chosen; the table's
 *     power saving row also uses a different RF path).
 *   - Noise floor: the sensitivity less the SF's demodulator SNR of DS Table 6-1. SNR is the
 *     burst's power over it.
 *   - Events while locked (chosen where the data sheet gives no time): PreambleDetected when the
 *     burst's preamble symbols have passed; HeaderValid (explicit header) at the end of the
 *     header, which is the first eight symbols after the preamble and its 4.25 sync symbols
 *     (6.25 for SF5 and SF6), DS 6.1.4; RxDone at the burst's end.
 *   - The receive timeout (SetRx, timeout x 15.625 us, DS 13.1.5) runs from when the receiver is
 *     ready and stops at HeaderValid, or at PreambleDetected after StopTimerOnPreamble(1)
 *     (DS 13.1.6). With an implicit header it stops when the sync symbols have passed (chosen).
 *     When it runs out: Timeout, the reception in hand is dropped, STDBY_RC. SetRx(0) waits for
 *     one packet; SetRx(0xFFFFFF) is continuous and stays in RX. SetLoRaSymbNumTimeout: in single
 *     mode, if nothing is locked SymbNum symbols after the receiver is ready, Timeout and STDBY_RC
 *     (DS 9.6 note, 13.4.9).
 *   - In explicit header mode the length, coding rate and CRC come from the header; the
 *     receiver's PayloadLength is not a limit (chosen). In implicit mode the receiver's length,
 *     coding rate and CRC setting are used; if they, or the header type, or LDRO, differ from the
 *     transmitter's the payload is corrupted (below). An explicit header receiver hearing an
 *     implicit header burst gives HeaderErr.
 *   - The payload is written at the RX base address in single mode, and after the last packet in
 *     continuous mode (DS 7.2), wrapping at 256, even when the CRC fails (DS 7.4). GetRxBufferStatus
 *     gives its length and start; GetPacketStatus gives RssiPkt (signal and noise together),
 *     SnrPkt (x4) and SignalRssiPkt (the signal), each in the steps of DS Table 13-80.
 *   - Collisions: another burst overlapping the locked one in time, on the receiver's channel
 *     (within the tolerance above), with the same SF and BW, and at or above the sensitivity,
 *     interferes whatever its sync word or IQ. The locked burst survives if it is at least 6 dB
 *     stronger than every such burst (capture). Otherwise it is corrupted: if the overlap began
 *     before the header ended (explicit header), HeaderErr at the header's end and nothing is
 *     written; else, at the end, RxDone and CrcErr when the packet carries a CRC, or RxDone alone
 *     with no CRC. In a corrupted payload each byte sent from the start of the overlap is XORed
 *     with the interfering burst's byte at the same place (chosen).
 *   - A burst that disappears before its end (the cable pulled out, the transmitter's switch
 *     opened, RXEN low): before the header ended, it is dropped and the receiver listens again;
 *     after, the demodulator runs to the length in the header and gives RxDone with CrcErr when
 *     the packet carries a CRC; the bytes after the loss are not written (chosen).
 *   - After RxDone: continuous mode stays in RX; otherwise the fallback mode. HeaderErr keeps
 *     listening.
 *   - GetRssiInst in RX: the noise floor plus every burst on the channel heard through RXEN.
 *     Outside RX it gives the last value measured.
 *
 * Channel activity detection (DS 6.1.5, 13.1.8, 13.4.7)
 *   - SetCad listens for 1, 2, 4, 8 or 16 symbols and half a symbol more. A burst on the channel
 *     with the receiver's SF, BW and IQ, at or above the sensitivity, present at any moment of that
 *     time while RXEN is high, is detected. cadDetPeak and cadDetMin are stored only. At the end:
 *     CadDone, and CadDetected if found; CAD_ONLY goes to STDBY_RC, CAD_RX on a detection goes to
 *     RX for cadTimeout x 15.625 us, counting a burst that began after the CAD began as caught
 *     from its start (chosen).
 *
 * IRQs (DS 13.3)
 *   - An event is logged in the IRQ register only if its IrqMask bit is set; DIO1 is high while
 *     any logged flag in Dio1Mask is set, and DIO2 likewise for Dio2Mask unless DIO2 drives the RF
 *     switch.
 */
#ifndef BLOCKS_E22_900M22S_H
#define BLOCKS_E22_900M22S_H

#include "graph/block.h"

#define E22_NPADS 22
#define E22_FAMILY "pins-e22-900m22s"

/* The time one step of the module covers: 1 us. */
#define E22_STEP_PS 1000000ull

/* The pads in chip_pins.h's form. ANT's kind "R" is an RF pad: it is not a logic pin, and its
 * signal is the ANT port. */
extern const char E22_PIN_LIST[];
extern const block_class_t E22_BLOCK;

enum {
    E22_PAD_RXEN = 6, E22_PAD_TXEN = 7, E22_PAD_DIO2 = 8, E22_PAD_VCC = 9, E22_PAD_DIO1 = 13,
    E22_PAD_BUSY = 14, E22_PAD_NRST = 15, E22_PAD_MISO = 16, E22_PAD_MOSI = 17, E22_PAD_SCK = 18,
    E22_PAD_NSS = 19, E22_PAD_ANT = 21,
};

/* What the chip is doing, for the bench window and tests. */
typedef enum {
    E22_OFF,            /* no supply */
    E22_RESET,          /* NRST held low */
    E22_STARTUP,        /* start-up and calibration after power-up, reset or a wake */
    E22_SLEEP,
    E22_STDBY_RC,
    E22_STDBY_XOSC,
    E22_FS,
    E22_RX,             /* receiving, or detecting channel activity */
    E22_TX,
} e22_mode_t;

block_t   *e22_create(void);
e22_mode_t e22_mode(const block_t *b);

#endif
