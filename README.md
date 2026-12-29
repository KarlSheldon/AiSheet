# AiSheet 1.0 (Amiga 68060 Spreadsheet)

Native **Motorola 68060** English spreadsheet for AmigaOS 3.1+ inspired by Softwood's **Final Calc**, named **`AiSheet`**, cross-compiled with GCC (`m68k-amigaos-gcc -m68060 -m68881 -O2 -std=c99 -noixemul`).

Uses **`toolbar.library` v47.1** (window-attached menus `WA_WindowMenu` and docked top toolbar `TB_DOCK_TOP`) with automatic graceful fallback to stock AmigaOS 3.1/3.2 `gadtools.library` pull-down menus and built-in 3D-beveled toolbars. Supports **Workbench (`-WB`)**, **CyberGraphX v40+ RTG (`-CL` / `--rtg`)**, and **native AGA (`-CN` / `--aga`)** displays.

## Highlights

- **Tabbed Top Toolbars & 9 Full Menus**:
  - Menus: `Project`, `Edit`, `View`, `Toolbars`, `Format`, `Sheet`, `Data`, `Insert`, `ARexx` with Right-Amiga shortcuts.
  - **Tabbed Toolbars across the top** (`Home` | `Format` | `Insert` | `Data`) showing 1 clean action row per tab with a one-click `Stack` toggle button (and independent switching via the `Toolbars` menu).
  - Formula bar with active cell coordinate box, `fx` helper, and live editing field.
  - Bottom multi-sheet tabs (`Sheet1`, `Sheet2`, `Sheet3`, `[+]`) and status bar with live selection `Sum`, `Avg`, `Cnt`, active font badge, and zoom indicator.
- **Memory-Bounded Dynamic Sparse Grid & Formula Engine**:
  - Sparse hash-table cell storage supporting up to **16,384 columns (`A`..`XFD`) × 1,048,576 rows**; empty cells consume zero RAM.
  - Cell text and formula buffers grow dynamically on the heap, bounded only by available Amiga RAM (`AvailMem(MEMF_ANY)`) up to a 64 KB safety cap per cell.
  - 45+ built-in functions (`SUM`, `AVERAGE`/`AVG`, `MIN`, `MAX`, `COUNT`, `COUNTA`, `COUNTIF`, `SUMIF`, `IF`, `AND`, `OR`, `NOT`, `ABS`, `ROUND`, `INT`, `FLOOR`, `CEIL`, `MOD`, `SQRT`, `POW`, `EXP`, `LN`, `LOG`, `LOG10`, `SIN`, `COS`, `TAN`, `PI`, `PMT`, `FV`, `PV`, `NPV`, `STDEV`, `VAR`, `MEDIAN`, `LEN`, `LEFT`, `RIGHT`, `MID`, `UPPER`, `LOWER`, `TRIM`, `CONCAT`, `VLOOKUP`, `HLOOKUP`, `INDEX`, `MATCH`, `TODAY`, `NOW`, `YEAR`, `MONTH`, `DAY`), 3D cross-sheet references (`Sheet2!A1`), Lotus 1-2-3 `@SUM(A1..A4)` compatibility, and circular reference detection (`#CIRC!`).
  - 64-level Undo/Redo, Row/Column Insert & Delete, Freeze Panes, and Selection Sorting (A-Z / Z-A).
- **Full Typography Engine (Intuition/Workbench + TrueType + OpenType + Intellifont)**:
  - **Intuition / Workbench Fonts**: Native `diskfont.library` / `graphics.library` bitmap font enumeration, ASL Font Requester selection, and offscreen `RastPort` glyph rendering (`topaz.font`, `helvetica.font`, `times.font`, `courier.font`, `xen.font`, etc.).
  - **TrueType (`.ttf`/`.ttc`)**, **OpenType CFF (`.otf`)**, and **Compugraphic Intellifont (`.type`/`.otag` + native `bullet.library` v39+ bridge)** with pure-C99 4×4 anti-aliased scanline rasterizer and 128-slot LRU glyph cache.
  - Bundled open-licensed fonts in `Fonts/`: `LiberationSans.ttf`, `LiberationSerif.ttf`, `Loma.otf`, `SoftTimes.otag`/`.type`.
- **Amiga Clipboard & Full DataTypes Import/Export**:
  - **Amiga Clipboard (`iffparse.library` / `clipboard.device` unit 0)**: Copy/Cut writes `FORM FTXT` (tab-delimited cells) and supports copying selection snapshots as `FORM ILBM`; Paste imports `FORM FTXT` into cells or `FORM ILBM` as embedded graphics.
  - **Amiga DataTypes (`datatypes.library` v39+)**: Import any installed Picture DataType (`GID_PICTURE` via `PDTM_READPIXELARRAY`) as an embedded graphic, import Text DataTypes (`GID_TEXT`) into cells, and export sheet/selection snapshots as IFF `FORM ILBM` or `FORM FTXT`.
- **Rich File Formats & PDF Export**:
  - **Export Selection or Whole Sheet as PDF 1.4** (exact `xref`, styled cells, fills, borders, embedded RGB Image XObjects, editable text blocks, and vector charts).
  - **Microsoft Excel**: Save & Load **`.xlsx`** (OOXML multi-sheet ZIP archive preserving formulas & values) and Save **`.xls`** (classic BIFF2 binary).
  - **Lotus 1-2-3**: Save & Load **`.wk1`** binary worksheet format.
  - **Comma/Tab Delimited**: Save & Load **`.csv`** (RFC 4180) and **`.tsv`**.
  - **Native Format**: Big-endian Amiga IFF **`FORM ASHT`** preserving all sheets, formulas, styles, column/row dimensions, embedded graphics, editable text blocks, and charts.
- **Embedded Graphics, Editable Text Blocks & Charts**:
  - Insert movable/resizable **Graphics** (IFF ILBM, BMP, PPM, or any Amiga DataType image).
  - Insert **Editable Text Blocks** directly over the sheet (click to select/drag/resize, double-click or press `F2` to edit text inline).
  - Insert live **Bar, Line, and Pie Charts** bound to any cell range.

## Building

```sh
# Run host regression tests + generate assets & Workbench icons
make host host-test icon

# Cross-compile Amiga 68060 executable + icons + support assets
# (uses Docker amigadev/crosstools:m68k-amigaos if m68k-amigaos-gcc is not on PATH)
./build-amiga.sh
```

## CLI Usage

```text
AiSheet                                 Launch GUI on Workbench screen
AiSheet -CL budget.asht                 Custom CyberGraphX RTG screen
AiSheet -CN budget.asht                 Custom native AGA screen
AiSheet --stacked-toolbars budget.asht  Start with stacked toolbars
AiSheet --tab <home|format|insert|data> Select initial toolbar tab
AiSheet --font Fonts/Loma.otf           Load TTF/OTF/Intellifont
AiSheet --list-fonts                    List loaded WB/TTF/OTF/Intellifont fonts
AiSheet --export-pdf out.pdf file.asht  Export whole sheet to PDF 1.4
AiSheet --export-pdf-sel out.pdf f.asht Export selection to PDF 1.4
AiSheet --export-xlsx out.xlsx f.asht   Save as Microsoft Excel (.xlsx)
AiSheet --export-xls out.xls f.asht     Save as Microsoft Excel BIFF2 (.xls)
AiSheet --export-wk1 out.wk1 f.asht     Save as Lotus 1-2-3 (.wk1)
AiSheet --export-csv out.csv f.asht     Save as CSV (.csv)
AiSheet --dump preview.ppm file.asht    Render WYSIWYG screenshot to PPM
AiSheet --arexx script.rexx file.asht   Execute ARexx script
```

## Documentation

- [User Manual](docs/MANUAL.md)
- [AmigaGuide Manual](docs/AiSheet.guide)

## License

MIT License — see [LICENSE](LICENSE).
