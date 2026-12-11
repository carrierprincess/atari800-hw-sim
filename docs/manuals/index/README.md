# Manuals index

A machine-readable index of the documents in `docs/manuals/`: the text of every page with
its position on the page, the page structure, and the part references found in the text.
Everything here is generated; do not edit it by hand.

    python3 tools/index_manuals.py                  rebuild this folder (about 6 minutes on 32 cores)
    python3 tools/index_manuals.py --cache DIR      keep the page readings in DIR; a rerun takes about a minute
    python3 tools/index_manuals.py --images DIR     also render the page images (not kept in the repository)
    python3 tools/index_manuals.py --images DIR --images-only
    python3 tools/index_manuals.py --check          validate what is on disk

Needs `pdfinfo`, `pdftotext`, `pdftoppm`, `tesseract` with English data, `magick` and `qpdf`.

## Files

| File | Holds |
| --- | --- |
| `manifest.json` | the list of documents and machines |
| `<machine>/<doc-id>.json` | one document: pages, lines, outline, page kinds, figures, references |
| `<machine>/refs.json` | the inverse index of one machine: reference -> where it appears |

Machines are `atari800`, `atari800xl`, `atari130xe`, `atari810`, `apple2`. All boxes are
`[x0, y0, x1, y1]` as fractions of the page, origin at the top left of the page image, so
they apply to a page image of any size.

## manifest.json

- `schema`: schema version (1). `ocr_dpi`: resolution pages were read at (300). `image_dpi`: resolution of the page images (150).
- `machines.<machine>.refs`: path of the inverse index; `counts`: distinct references per group.
- `documents[]`:
  - `id`, `machine`, `title`, `file` (under `docs/manuals/`), `index` (path of the document file), `pages`, `sha256` of the source file.
  - `text.policy`: `layer` (typeset PDF: its own text is used, pictures on the page are read by OCR), `ocr` (scan: every page is read by OCR), `ocr-tiles` (one large picture read in overlapping tiles).
  - `text.page_sources`: pages per source. `text.mean_conf`: mean of the page confidences.
  - `page_kinds`: pages per kind. `image_pattern`: page image name, a printf pattern on the page number.

## Document file

One page per line. Top-level fields: `schema`, `id`, `machine`, `title`, `file`, `sha256`,
`pages_count`, `text` (as in the manifest), `page_kinds` (kind -> page numbers), `outline`,
`figures`, `pages`.

`pages[]`:

- `n`: page number, from 1. `size`: page size in points (pixels for the 800XL schematic picture, marked `size_unit`).
- `source`: `text-layer`, `text-layer+ocr`, `ocr` or `none` (nothing read).
- `conf`, `conf_kind`: `ocr-mean-word-confidence` (0..100, mean confidence of the words kept) or
  `text-layer-sanity` (percent of words that are printable and contain a letter or digit).
- `words`: words on the page. `rot`: directions text was read in, main direction first
  (0 upright; 90, 180, 270 = the page was turned clockwise by that much before reading).
- `kind`: `schematic`, `parts_list`, `component_location`, `flowchart`, `waveform`, `figure`,
  `table`, `contents`, `blank`, `text` or `unknown`. `kind_by` says which rule decided;
  `kind_evidence` holds the numbers it used (words, share of words in running text, designators,
  part numbers, YES/NO labels, keywords found, captions).
- `boards`: boards named on the page (`motherboard`, `cpu`, `ram`, `rom`, `power-supply`,
  `keyboard`, `side`, `rear`, `data-separator`), from phrases such as "CPU BOARD". Empty when none is named.
- `image`: page image name under the `--images` folder.
- `lines[]`: `t` text exactly as read, `b` box, `c` mean word confidence (OCR lines), `r` direction
  when not upright, `s` (`layer` or `ocr`) in documents of policy `layer`. In tables a line is often
  one cell; join cells of a row by their `b`.
- `refs[]`: `k` kind (`designator`, `chip`, `atari_part`, `signal`, `pin`), `id`, `b` box of the word,
  `c` word confidence (OCR), `raw` the text as read when it differs from `id`.

`outline[]`: `title`, `level`, `page`, `pages` (first and last page), `by` (`bookmark` from the PDF,
`detected` from a SECTION / CHAPTER / APPENDIX line), `b` and `next_line` (the line under a detected
heading, usually its name). `figures[]`: `page`, `b`, `caption`, `caption_b`, `box_by` (how the box
was estimated: from the caption to the nearest running text, or the whole page), `what`.

## References

A reference exists only because a word on that page reads that way.

- `designator`: a known letter group followed by digits (`U7`, `A302`, `Z505`, `CR1`, `R403`, ...).
  On the Apple II, board positions `A1`..`K14` as well. `A0`..`A15` and `D0`..`D7` are signals, not parts.
- `chip`: type numbers and names (`6502C`, `74LS138`, `4164`, `1771`, `ANTIC`, `POKEY`, `MMU`, ...).
- `atari_part`: `C0xxxxx`, `CA0xxxxx`. The manuals print the first zero as a letter O; `id` uses the digit.
- `signal`: names from a fixed list (`PHI2`, `R/W`, `HALT`, `RD4`, `RD5`, `CCTL`, `S4`, `S5`, `IRQ`, `NMI`, `RDY`, ...).
- `pin`: `J1-12`, `A101-16`.

Normalization is limited to the unambiguous cases: in the digits of a designator or part number
`O`/`o` become `0` and `I`/`l`/`i` become `1` (`RII2` -> `R112`, `Co61618` -> `C061618`), and a
part number printed with a gap is joined (`CO 12296`). `raw` keeps what was read.

`<machine>/refs.json`: groups `designators`, `chips`, `atari_parts`, `signals`, `pins`; each maps
an id to a list of `{doc, page, b, kind, boards?, raw?}`. The same designator is a different part
on different machines, so there is one file per machine. On the Atari 800 the designators also
differ between the motherboard, CPU board, RAM/ROM boards and power supply: use `boards` when the
page names exactly one board, otherwise the page does not say.

## Worked example: where is U7 on the 800XL

1. `manifest.json` -> `machines.atari800xl.refs` = `atari800xl/refs.json`.
2. `designators.U7` in that file has one entry:
   `{"doc":"atari800xl-schematic","page":1,"b":[0.325,0.1972,0.332,0.2035],"kind":"schematic"}`.
3. The document's `image_pattern` gives `atari800xl-schematic/p0001.jpg`; the box is 0.7% of the
   sheet wide at 32.5% from the left, 19.7% from the top. On the sheet that is the label inside
   the ANTIC symbol.

The index gives no page of the field service manual for U7: its text as read never says "U7".
Its parts list (pages 37 to 40) is found through part numbers and designators such as `J4`.

## How text was obtained

- The two typeset manuals (Atari 400/800 and XE field service manuals) carry real text; it is used
  as is, and words inside their pictures are added by OCR.
- The scans are read by OCR at 300 dpi. Some carry an embedded text layer from an earlier
  conversion; on the pages compared it was no better ("Read/Wr ite", "C01l988") and it has no
  confidence figures, so it is not used. Tested at 200, 300 and 400 dpi: clean pages read the same,
  300 found the most confident words on the large drawings.
- Pages that are not clean running text are also read turned by 90, 180 and 270 degrees.

## Measured accuracy

Designators counted by eye on the rendered page against the index:

| Page | Kind | On the page | Found | Missed | Wrong |
| --- | --- | --- | --- | --- | --- |
| 400/800 PAL manual p110 | flowchart, typed | 15 | 15 | 0 | 0 |
| 400/800 PAL manual p200, top third | parts list, typed | 6 | 6 | 0 | 0 |
| 800XL manual p38, top half | parts list, faded print | 16 | 13 | 3 | 1 (`J8` read as `J3`) |
| 800XL schematic, 1300x1000 px region | hand-lettered drawing | 17 | 1 | 16 | 0 |
| 810 side board schematic p1, region | hand-lettered drawing | 16 | 0 | 16 | 3 |

Typed pages are usable. Hand-lettered schematics are not: most designators are missed and a
share of those found are misreadings, so filter schematic references by `c` and do not treat an
absent designator as absent from the sheet. Part numbers sometimes gain a digit (`C0014397` for
`C014397`).

## Checked facts

`--check` validates the schema, every box, every sha256, that `refs.json` agrees with the pages,
and 24 facts read by eye from the rendered pages (listed in `FACTS` in the tool).

## Page images

`--images DIR` writes `DIR/<doc-id>/pNNNN.jpg`: JPEG, 150 dpi, quality 60 (1105 files, 119 MB,
108 kB a page on average; the 800XL schematic is copied unchanged). Lettering on the schematics
is legible at that size.
