# Jezebel footprints

Footprints for the parts whose footprint name did not resolve, fetched from real sources on 2026-12-11.
None is hand-drawn. Nothing here is wired into the generator yet: the last column of the first table gives
the footprint string to use in `tools/make_jezebel.py` and the sheet modules.

- Library: `hardware/jezebel/jezebel.pretty/` (49 footprints). It needs an `fp-lib-table` entry named `jezebel`
  pointing at `${KIPRJMOD}/jezebel.pretty`; none is written yet.
- Models: `hardware/jezebel/3d/` holds the VRML model of each fetched part (41 files). The STEP models are
  larger and were left out of the repository.
- Source of most parts: the JLCPCB/EasyEDA part library, fetched by supplier number. Its footprints are
  contributed by users and can be wrong; the check column says how far each was checked.
- The survey covered both builds (the ATX main board and the everything-on-one-board build): 179 distinct
  footprint names, 60 of which did not resolve.

## Check levels

- **checked against data sheet**: the dimensions named were read from the part's data sheet and agree.
  The full land pattern was not compared pad by pad.
- **matches the stock KiCad footprint for the same part**: pad count, pitch and pad span agree with the
  KiCad library's footprint for that part or package.
- **pad count only**: the file loads in KiCad and its pads were counted and compared with the symbol's pins.
- **MISMATCH**: something disagrees and needs a decision.

Every file was loaded with KiCad 10 to confirm it parses. No footprint was compared with a physical part.

## Footprints obtained

| Part | Supplier number | Was | Footprint to use | File | Source | Check | Pads against the symbol | Sheets |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| XT60 male | C98732 | `jezebel:XT60PW-M` | `Connector_AMASS:AMASS_XT60PW-M_1x02_P7.20mm_Horizontal` | (stock) | KiCad stock library | stock footprint for the named part (JLCPCB C98732) |  | power |
| 12 V 8-pin | none | `jezebel:Molex_MiniFit-Jr_5566-08A_2x04_P4.20mm_Vertical` | `Connector_Molex:Molex_Mini-Fit_Jr_5566-08A_2x04_P4.20mm_Vertical` | (stock) | KiCad stock library | stock footprint for the named Molex part; no supplier number chosen |  | power |
| AHT20 | C2757850 | `jezebel:AHT20_DFN-6_3x3mm` | `jezebel:AHT20` | AHT20.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name SENSOR-SMD_L3.0-W3.0-P1.00-BR) | checked against data sheet: 3 x 3 mm body read; pad pitch not read | 6 pad names, all equal the symbol's | io |
| Card slot 1, Card slot 2 | C2759888 | `jezebel:DDR4_SODIMM_260_ASAA821` | `jezebel:ASAA821-H4SB5-7H` | ASAA821-H4SB5-7H.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-SMD_ASAA821-H4SB5-7H) | matches the stock KiCad footprint for the same part (SODIMM-260_DDR4: pad span 16.1 x 67.6 mm, 0.5 mm) | 262 pad names against 260 symbol pins; pads with no symbol pin: 261, 262 | cards |
| CARTRIDGE | none | `jezebel:Cartridge_2x15_Edge` | `jezebel:Atari_Cartridge_2x15` | Atari_Cartridge_2x15.kicad_mod | extracted unchanged from the routed 130XE board in this repository (hardware/atari130xe/atari130xe.kicad_pcb) | pad names equal the symbol's | 30 pad names, all equal the symbol's | core |
| ECI | none | `jezebel:ECI_2x07_Edge` | `jezebel:Atari_ECI_2x07` | Atari_ECI_2x07.kicad_mod | extracted unchanged from the routed 130XE board in this repository (hardware/atari130xe/atari130xe.kicad_pcb) | pad names equal the symbol's | 14 pad names, all equal the symbol's | core |
| Keyboard | none | `jezebel:Keyboard_1x24` | `jezebel:Atari_XE_Keyboard_1x24` | Atari_XE_Keyboard_1x24.kicad_mod | extracted unchanged from the routed 130XE board in this repository (hardware/atari130xe/atari130xe.kicad_pcb) | pad names equal the symbol's | 24 pad names, all equal the symbol's | core |
| Composite in | C18080 | `jezebel:RCA_AV-5` | `jezebel:AV-5_RCA` | AV-5_RCA.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-TH_AV-5) | pad count only | 2 pad names, all equal the symbol's | video |
| BH1750FVI | C78960 | `jezebel:BH1750_WSOF6I` | `jezebel:BH1750FVI_WSOF6I` | BH1750FVI_WSOF6I.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name WSOF-6_L2.6-W1.6-P0.50-TL-EP) | pad count only | 7 pad names against 6 symbol pins; pads with no symbol pin: 7 | io |
| BMP581 | C5362283 | `jezebel:BMP581_LGA-10_2x2mm` | `jezebel:BMP581_LGA-10` | BMP581_LGA-10.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name LGA-10_L2.0-W2.0-P0.50-TL_BMP581) | checked against data sheet: 2.0 x 2.0 mm, 10 pads read; pitch not read | 10 pad names, all equal the symbol's | io |
| 1.0uH | C913245 | `jezebel:L_Bourns_SRP4020TA_4.5x4.1mm` | `jezebel:Bourns_SRP4020TA` | Bourns_SRP4020TA.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name IND-SMD_L4.5-W4.1_SRP4020TA) | pad count only | 2 pad names, all equal the symbol's | power |
| 3.3uH | C167219 | `jezebel:L_FXL0630` | `jezebel:Changjiang_FXL0630` | Changjiang_FXL0630.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name IND-SMD_L7.0-W6.6) | matches the stock KiCad footprint for the same part (L_Changjiang_FXL0630: 6.0 against 6.05 mm) | 2 pad names, all equal the symbol's | cell |
| Monitor | none | `jezebel:DIN-5_Monitor` | `jezebel:CUI_SDS-50J` | CUI_SDS-50J.kicad_mod | extracted unchanged from the routed 130XE board in this repository (hardware/atari130xe/atari130xe.kicad_pcb) | pad names equal the symbol's; no supplier number chosen | 6 pad names, all equal the symbol's | core |
| MIDI IN, MIDI OUT, MIDI THRU | C23689428 | `jezebel:DIN-5_180deg` | `jezebel:DIN-504_Legion_C23689428` | DIN-504_Legion_C23689428.kicad_mod | this repository (hardware/multiserial), from the EasyEDA library and corrected to the maker's drawing | project copy; supplier number C23689428 is not in the sheet | 7 pad names against 6 symbol pins; pads with no symbol pin: 7 | audio |
| ESP32-C6-WROOM-1-N4 | C6034714 | `jezebel:ESP32-C6-WROOM-1` | `jezebel:ESP32-C6-WROOM-1` | ESP32-C6-WROOM-1.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name WIRELM-SMD_ESP32-C6-WROOM-1) | checked against data sheet: 18.0 mm width, 1.27 mm pitch, 28 pads and a nine-pad ground; ground pads 30 to 37 renumbered 29 to match the symbol (8 pads) | 29 pad names, all equal the symbol's | usb |
| ESP32-WROVER-IE-N16R8 | C701352 | `jezebel:ESP32-WROVER-E` | `jezebel:ESP32-WROVER-E` | ESP32-WROVER-E.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name WIFI-SMD_ESP32-WROVER-E-N8R2) | pad count only | 39 pad names, all equal the symbol's | usb |
| FJ3261AH | C10694 | `jezebel:Display_2x7seg_0.36in_10pin` | `jezebel:FJ3261AH` | FJ3261AH.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name LED-SEG-TH_10P-L14.7-W13.7-P2.54-S10.16-BL) | pad count only | 10 pad names, all equal the symbol's | svc |
| 15A | C136393 | `Fuse:Fuse_2410_6125Metric` | `jezebel:Fuse_2410_C136393` | Fuse_2410_C136393.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name F2410) | pad count only | 2 pad names, all equal the symbol's | power |
| CM HDMI out, HDMI in, HDMI out | C2858275 | `jezebel:HDMI_A_19PIN_043` | `jezebel:HDMI-19PIN-043` | HDMI-19PIN-043.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name HDMI-SMD_HDMI-19PIN-043) | pad count only; shell pads renumbered from 20 to SH to match the symbol (4 pads) | 20 pad names, all equal the symbol's | compute, video |
| CM1 Ethernet, CM2 Ethernet | C54408 | `jezebel:RJ45_HR911130A` | `jezebel:HR911130A` | HR911130A.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name RJ45-TH_HR911130A) | pad count only | 16 pad names against 17 symbol pins; symbol pins with no pad: 1, 10, 15, 16, 17, 2, 3, 4, 5, 6 ...; pads with no symbol pin: P1, P10, P2, P3, P4, P5, P6, P7, P8, P9 ... | compute |
| M.2 key E | C41430841 | `jezebel:M2_E_HYCW21E` | `jezebel:HYCW21E-05NGFF-320B` | HYCW21E-05NGFF-320B.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-SMD_HYCW21E-05NGFF-320B) | pad count only | 69 pad names against 67 symbol pins; pads with no symbol pin: 76, 77 | cards, slots |
| M.2 key M | C41430851 | `jezebel:M2_M_HYCW25M` | `jezebel:HYCW25M-05NGFF-230B` | HYCW25M-05NGFF-230B.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-SMD_67P-P0.50_HYCW25M-05NGFF-230B) | pad count only | 69 pad names against 67 symbol pins; pads with no symbol pin: 76, 77 | cards, slots |
| 33uH | C2879698 | `jezebel:L_12.5x12.5mm` | `jezebel:IND_12.5x12.5_C2879698` | IND_12.5x12.5_C2879698.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name IND-SMD_L12.3-W12.3) | pad count only | 2 pad names, all equal the symbol's | cards |
| 10uH | C84608 | `jezebel:L_5x5mm` | `jezebel:IND_5x5_C84608` | IND_5x5_C84608.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name IND-SMD_L5.0-W5.0) | pad count only | 2 pad names, all equal the symbol's | cards |
| 20mA LOOP | C474922 | `TerminalBlock:TerminalBlock_bornier-4_P5.08mm` | `jezebel:KF128-2.54-4P` | KF128-2.54-4P.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-TH_4P-P2.54_KF128-2.54-4P) | MISMATCH with the schematic's footprint name: this part is 2.54 mm pitch, the sheet asks for 5.08 | 4 pad names, all equal the symbol's | comms |
| Output 1, Output 2, Output 3, Output 4 | C474881 | `TerminalBlock:TerminalBlock_bornier-2_P5.08mm` | `jezebel:KF301-5.0-2P` | KF301-5.0-2P.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-TH_P5.00_KF301-5.0-2P) | MISMATCH with the schematic's footprint name: this part is 5.00 mm pitch, not 5.08 | 2 pad names, all equal the symbol's | io |
| HF antenna | C2837587 | `jezebel:BNC_KH-BNC50-3511` | `jezebel:KH-BNC50-3511` | KH-BNC50-3511.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name ANT-TH_KH-BNC50-3511) | pad count only | 4 pad names against 2 symbol pins; pads with no symbol pin: 3, 4 | io |
| MLT-8530 | C94599 | `jezebel:Buzzer_MLT-8530` | `jezebel:MLT-8530` | MLT-8530.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name BUZ-SMD_4P-L8.5-W8.5-P8.50-BR) | pad count only | 4 pad names against 2 symbol pins; pads with no symbol pin: 3, 4 | io |
| MMC5603NJ | C404328 | `jezebel:MMC5603NJ_WLP-4_0.8x0.8mm` | `jezebel:MMC5603NJ_WLP-4` | MMC5603NJ_WLP-4.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name FLIPCHIP-4_L0.8-W0.8-R2-C2-P0.40-TL) | checked against data sheet: 0.8 x 0.8 mm, 0.40 mm pitch | 4 pad names, all equal the symbol's | io |
| ATX 24-pin | C114088 | `jezebel:Molex_MiniFit-Jr_5566-24A_2x12_P4.20mm_Vertical` | `jezebel:Molex_39281243` | Molex_39281243.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-TH_39281243) | matches the stock KiCad footprint for the same part (Molex_Mini-Fit_Jr_5566-24A: 46.2 x 5.5 mm, 4.2 mm) | 24 pad names, all equal the symbol's | power |
| FUJINET | C2906280 | `jezebel:SW_DPDT_MST22D18G2` | `jezebel:MST22D18G2` | MST22D18G2.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name SW-SMD_MST22D18G2) | pad count only | 6 pad names, all equal the symbol's | usb |
| G6K-2F 5V | C47190 | `jezebel:Relay_Omron_G6K-2F` | `jezebel:Omron_G6K-2F` | Omron_G6K-2F.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name RELAY-SMD_G6K-2F-X-XX) | MISMATCH against the stock KiCad footprint Relay_DPDT_Omron_G6K-2F (this one 3.2/2.2/2.2 mm pads over 7.6 mm, rows 7.02 mm; stock 2.54 mm over 7.62 mm, rows 7.0 mm): check Omron's drawing | 8 pad names, all equal the symbol's | comms |
| AC7Z020 J29, AC7Z020 J30 | C2843222 | `jezebel:Panasonic_AXK6A2337YG_2x60_P0.5mm` | `jezebel:Panasonic_AXK6A2337YG` | Panasonic_AXK6A2337YG.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-SMD_120P-P0.50_AXK6A2337YG) | pad count only; 0.5 mm pitch | 120 pad names, all equal the symbol's | venus |
| Slot 1, Slot 2, Slot 3, Slot 4, Slot 5, Slot 6, Slot 7 | C404104 | `jezebel:PCIe_164P_3113-113T` | `jezebel:PCIe_164P_C404104` | PCIe_164P_C404104.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-SMD_164P-P1.00-V_3133) | pad count only; 1.0 mm pitch, 89.0 mm long | 166 pad names against 164 symbol pins; pads with no symbol pin: 165, 166 | slots |
| PCM3168A | C529289 | `Package_QFP:HTQFP-64-1EP_10x10mm_P0.5mm_EP8x8mm` | `jezebel:PCM3168A_HTQFP-64` | PCM3168A_HTQFP-64.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name TQFP-64_L10.0-W10.0-P0.50-LS12.0-BL-EP) | matches the stock KiCad footprint for the same part (Texas_TQFP-64-1EP_10x10mm_P0.5mm_EP8x8mm: 11.4 against 11.35 mm lead span) | 65 pad names, all equal the symbol's | audio |
| DC jack 5.5/2.5 | C22359705 | `jezebel:PJ-002BH` | `jezebel:PJ-002BH` | PJ-002BH.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name DC-IN-TH_PJ-002BH) | pad count only; data sheet on disk, hole positions not compared | 3 pad names, all equal the symbol's | power |
| HEADPHONES, LINE IN, LINE OUT, MIC | C18185602 | `jezebel:Jack_3.5mm_PJ-320A` | `jezebel:PJ-320A` | PJ-320A.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name AUDIO-TH_PJ-320A-4P-DIP) | pad count only | 4 pad names against 4 symbol pins; symbol pins with no pad: 1, 2, 3, 4; pads with no symbol pin: A, B, C, D | audio |
| L76KB-A58 | C2916234 | `jezebel:Quectel_L76KB-A58_C2916234` | `jezebel:Quectel_L76KB-A58_C2916234` | Quectel_L76KB-A58_C2916234.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 | matches the stock KiCad footprint for the same part (RF_GPS:Quectel_L76: 18 pads, 1.1 mm, 8.8 mm span); the project's own corrected copy is used; the fresh download agrees with it on pad count and pitch | 18 pad names, all equal the symbol's | io |
| RClamp0524P | C3008054 | `jezebel:DFN2510-10` | `jezebel:RClamp0524P_USON-10` | RClamp0524P_USON-10.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name USON-10_L2.5-W1.0-P0.50-BL) | matches the stock KiCad footprint for the same part (USON-10_2.5x1.0mm_P0.5mm) | 10 pad names, all equal the symbol's | compute, video |
| SATA data | C49568033 | `jezebel:SATA_7P_SATA-004-M07S1BY-B` | `jezebel:SATA-004-M07S1BY-B` | SATA-004-M07S1BY-B.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name SATA-TH_SATA-004-M07S1BY-B) | pad count only | 9 pad names against 7 symbol pins; pads with no symbol pin: 8, 9 | store |
| SIO | none | `jezebel:SIO_Receptacle_Lrg_ThruHole` | `jezebel:SIO_Receptacle_Lrg_ThruHole` | SIO_Receptacle_Lrg_ThruHole.kicad_mod | this repository (hardware/serial850) | project copy | 13 pad names, all equal the symbol's | core |
| nano-SIM | C266888 | `jezebel:SIM_SMN-303` | `jezebel:SMN-303` | SMN-303.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name SIM-SMD_SMN-303) | pad count only; data sheet is a drawing with no text | 11 pad names against 8 symbol pins; symbol pins with no pad: SH; pads with no symbol pin: 10, 11, 8, 9 | cell |
| 10MHz TCXO | C51822847 | `Oscillator:Oscillator_SMD_Abracon_ASTX-H11-4Pin_2.5x2.0mm` | `jezebel:TCXO_2.5x2.0_C51822847` | TCXO_2.5x2.0_C51822847.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name OSC-SMD_4P-L2.5-W2.0-P1.50-BL) | pad count only | 4 pad names, all equal the symbol's | io |
| M.2 key B, cellular | C590859 | `jezebel:M2_B_2199230-3` | `jezebel:TE_2199230-3` | TE_2199230-3.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name PCIE-SMD_2199230-3_1) | pad count only | 69 pad names against 67 symbol pins; pads with no symbol pin: 76, 77 | cell |
| CM1 module, CM2 module | C2766246 | `jezebel:SODIMM_260_TE_2309413` | `jezebel:TE_2309413-1` | TE_2309413-1.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-SMD_2309413-1) | pad count only; 0.5 mm pitch, same 16.1 mm row spacing as the DDR4 socket | 262 pad names against 260 symbol pins; pads with no symbol pin: 261, 262 | compute |
| CARD (removable), SYSTEM CARD (fixed) | C20613191 | `jezebel:microSD_TF-01A` | `jezebel:TF-01A` | TF-01A.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (the footprint of C91145) | C20613191 is not in the EasyEDA library; C91145 is the same maker's TF-01A, and the two were not compared | 13 pad names against 10 symbol pins; symbol pins with no pad: SH; pads with no symbol pin: 10, 11, 12, 13 | store |
| FUJINET CARD, RECOVERY CARD | C91145 | `jezebel:microSD_TF-01A` | `jezebel:TF-01A` | TF-01A.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name TF-SMD_TF-01A) | pad count only | 13 pad names against 10 symbol pins; symbol pins with no pad: SH; pads with no symbol pin: 10, 11, 12, 13 | svc, usb |
| TPS259474L | C2864845 | `jezebel:Texas_RPW0010A_VQFN-HR-10_2x2mm` | `jezebel:TPS25947_RPW_VQFN-10` | TPS25947_RPW_VQFN-10.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name VQFN-10_L2.0-W2.0-P0.45-TL) | checked against data sheet: 2 x 2 mm, 0.45 mm pitch, 10 pads; land pattern not compared | 10 pad names, all equal the symbol's | cards, slots |
| TS3DV642 | C157482 | `jezebel:WQFN-42-1EP_3.5x9mm_P0.5mm` | `jezebel:TS3DV642_WQFN-42` | TS3DV642_WQFN-42.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name WFQFN-42_L9.0-W3.5-P0.50-BL-EP) | matches the stock KiCad footprint for the same part (WQFN-42-1EP_3.5x9mm_P0.5mm_EP2.05x7.55mm) | 43 pad names, all equal the symbol's | compute |
| CM1 USB 3, CM2 USB 3 | C7501850 | `jezebel:USB3_A_HC-L168` | `jezebel:USB3_A_C7501850` | USB3_A_C7501850.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name USB-TH_USB3.0-A) | pad count only | 10 pad names against 10 symbol pins; symbol pins with no pad: SH; pads with no symbol pin: 10 | compute |
| CR2032 | C7498148 | `jezebel:BatteryHolder_XDCR-2032-603` | `jezebel:XDCR-2032-603` | XDCR-2032-603.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name BAT-SMD_XDCR-2032-603) | pad count only | 2 pad names, all equal the symbol's | svc |
| SATA | C19193804 | `jezebel:SATA_22P_XUTS-2218-0127` | `jezebel:XUTS-2218-0127_SATA22` | XUTS-2218-0127_SATA22.kicad_mod | JLCPCB/EasyEDA part library, by supplier number, converted with easyeda2kicad 1.0.1 (library name CONN-SMD_SATA7-15-LT) | pad count only | 24 pad names against 22 symbol pins; pads with no symbol pin: 23, 24 | store |
| INA226 | C49851 | `Package_SO:VSSOP-10_3x3mm_P0.5mm` | `Package_SO:MSOP-10_3x3mm_P0.5mm` | (stock) | KiCad stock library | stock name corrected; not compared with TI's DGS drawing |  | compute |

## Changes made to downloaded files

- Each file's internal name was set to its file name, and its model path to `${KIPRJMOD}/3d/<name>.wrl`.
- `ESP32-C6-WROOM-1`: ground pads 30 to 37 renumbered 29, the symbol's ground pin.
- `HDMI-19PIN-043`: the four shell pads renumbered from 20 to SH, the symbol's shell pin.
- `ASAA821-H4SB5-7H` and `TE_2309413-1`: a silkscreen text containing a space was quoted so KiCad loads the file.
  Both carry the library author's silkscreen words ("DDR4", "FOXCONN", "DATE CODE"), to be removed at layout.
- No pad was moved, resized, added or removed.

## Mismatches and questions

- **20mA LOOP** (C474922): with the schematic's footprint name: this part is 2.54 mm pitch, the sheet asks for 5.08.
- **Output 1, Output 2, Output 3, Output 4** (C474881): with the schematic's footprint name: this part is 5.00 mm pitch, not 5.08.
- **G6K-2F 5V** (C47190): against the stock KiCad footprint Relay_DPDT_Omron_G6K-2F (this one 3.2/2.2/2.2 mm pads over 7.6 mm, rows 7.02 mm; stock 2.54 mm over 7.62 mm, rows 7.0 mm): check Omron's drawing.
- **Pad names that differ from the symbol** are listed in the table. The generator must either map them or the
  symbol must be renamed; neither is done. The ones that carry signals: the 3.5 mm jack (pads A to D against pins
  1 to 4), the RJ45 (pads P1 to P9, 11 to 14 and two shield pads against the sheet's placeholder numbers), the
  nano-SIM holder, the microSD socket, the USB 3 socket (pad 10 is the shell), and the BNC, buzzer and battery
  parts with extra mechanical pads.
- **Compute module socket and old card slot**: both footprints are generic DDR4 SO-DIMM patterns in the
  library; the standoff and latch geometry for a Jetson-layout module was not checked.
- **Card slot connector C404104**: the library names it `CONN-SMD_164P-P1.00-V_3133`; the sheet calls the part
  3113-113T. Pads are A1 to A82 and B1 to B82 as the symbol, plus two mounting pads.

## Still missing

| Footprint name in the schematic | Part | Sheets | Why |
| --- | --- | --- | --- |
| `TerminalBlock:TerminalBlock_bornier-5_P5.08mm` | RS-485 | comms | no supplier number chosen; no stock footprint of that name (stock 5-way 5.08 mm blocks exist under maker names) |
| `jezebel:DIP-28_W7.62mm_W15.24mm_Socket` | DIP-28 position | proto | a dual-width position has no real part; stock Package_DIP:DIP-28_W15.24mm_Socket and DIP-28_W7.62mm_Socket exist separately |
| `jezebel:L_0806_2016Metric` | 3.3uH | usb | no supplier number chosen |
| `jezebel:L_12.5x12.5mm` | 150uH | cards | no supplier number chosen for the 150 uH part |
| `jezebel:MiniDIN-4` | S-video in | video | no supplier number chosen; none found on the mirror by name |
| `jezebel:MiniDIN-8_Horizontal` | RS-422 | comms | no supplier number chosen; none found on the mirror by name |
| `jezebel:Optical_PLR135` | S/PDIF OPTICAL IN | audio | PLR135 not found on the mirror |
| `jezebel:Optical_PLT133` | S/PDIF OPTICAL OUT | audio | PLT133 not found on the mirror |
| `jezebel:RCA_Jack` | LINE IN L, LINE IN R, LINE OUT L, LINE OUT R, S/PDIF COAX IN | audio | no supplier number chosen (candidates seen on the mirror: RCJ-013 C4992378, RCJ-012 C4991691; not fetched) |

Also not obtained: nothing was looked up behind a sign-in (SnapEDA, Ultra Librarian, maker portals). The ZIF
sockets belong to a board that is not drawn yet and were not looked for.

## Card edge for the cards

KiCad's stock library has the card-side fingers for the slot connector: `Connector_PCBEdge:BUS_PCIexpress_x16`
(164 fingers, A1 to B82) and the M.2 card edges. They are standard patterns and were not fetched.

