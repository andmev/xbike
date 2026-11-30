# Display typography: rules and three proposals

Status: **option A chosen and implemented.** Its faces are the firmware's, in `tools/fw/gen_screen_glyphs.py`;
`firmware/core/src/screen_render.cpp` draws the grid below, and `tools/fw/tests/test_type_preview.py` checks the
golden images against `type_preview.py`'s option A composition pixel for pixel. B and C remain as proposal data.
One addition to rule 16: where the word fits, the check stands at its place from the confirmation's first step; after
"CHECK LEVEL" the check alone at the right margin. The Info line shows at most 15 characters of the version.

- Glyphs: option A in `tools/fw/gen_screen_glyphs.py`; B and C in `tools/fw/type_options.py` (hand-made pixel rows).
- Screens and sheets: `python3 tools/fw/type_preview.py` writes `docs/typography/*.png`; `--check` runs the
  self-review below.
- Sheets: `ride_compare.png` (the ride screen: A, B, C, and at Dim), `option_a.png`, `option_b.png`,
  `option_c.png` (every screen in that option), `glyphs_a.png`, `glyphs_b.png`, `glyphs_c.png` (every glyph).
  Each panel pixel is drawn as a 3 x 3 dot on a grey grid, as the panel looks.

## The panel

SSD1306, 128 x 64, one bit, white on black, read at arm's length on a moving bike. At Dim it looks grey and the
light of a lit pixel spreads a little into its neighbours, so a one-pixel hole between strokes disappears. The
renderer keeps column 127 and row 63 free for the burn-in offset: the design area is 127 x 63.

## Rules

1. **Draw each size on its own grid; never scale or rasterise one outline.** The current numerals are one round-pen
   drawing rasterised at 22 x 39 and 10 x 15, with pens of 5.6 and 3.0 px. A pen that is not a whole number of
   pixels gives stems of 5 in one place and 6 in the next, and stray pixels where strokes meet: the review below
   finds 27 such faults in the current numerals. Bitmap-type designers draw each size separately for this reason
   (TrueType hinting exists to force the same result from outlines). [1][2][3]
2. **One whole-pixel stem per size and direction.** Verticals V, horizontals H, H equal to V or one pixel thinner
   (A 5/5, B 5/4, C 6/5 at the large size). Stems of one weight "break at the same time" and read as one face; a
   horizontal looks heavier than a vertical of the same width, so a thinner one looks equal. [1][2]
3. **Counters at least as wide as the stem, and never under 2 px.** A counter narrower than the stem reads as a
   blob; a 1-px gap fills in at Dim. This is why 4 stays open and why the medium numerals got wider (10 to 11-12
   px). [1][3]
4. **Rounds from straight stems and a corner table; no spurs.** A round is a rectangle whose corners are cut by a
   fixed step table (A: a 45-degree chamfer 4-3-2-1; B: a superellipse 6-4-3-2-1-1; C: 4-2-1-1), the inner corner
   keeps a 1-px fillet. Every round of one size then has the same curve, and nothing is left over: no lit pixel with
   fewer than two lit neighbours, one connected part per digit.
5. **Diagonals are wider than stems.** The horizontal run of the 2 and 7 diagonals is about 1.4 times the stem (A:
   7 for a stem of 5), so the stroke measured across is as heavy as a stem.
6. **No optical overshoot at one bit.** One pixel at 44 px is 2.3 %, within a normal overshoot, but on the panel it
   is a visible step against the flat 1, 4, 7 and it breaks the baseline that the units and the prompt box share.
   Chamfered and superelliptic rounds are flat over most of their width, so they do not look short.
7. **Tabular digits for every changing value.** One cell width per size; 1 sits in its cell with a flag (and a foot
   in C) so a field never jumps as the value changes from 99 to 100. [4]
8. **Cap height and baseline grid.** Captions have a cap height of 7 rows. The body's baseline is row 61 (two rows
   above the design area's edge, room for the prompt box); the large numerals stand on it, the lower medium number
   and every unit stand on it; the Info lines sit on a 12-row pitch ending on it.
9. **Tracking: 1 px by default, 2 px for all-caps labels, 1 px inside values.** Capitals at a small size need extra
   letter space (Practical Typography: 5-12 %; Google Fonts: large caps need none, small caps do); one extra pixel at
   a cap height of 7 is 14 %. A value (3912, 0.3.0-DEV) keeps 1 px so it reads as one word. [5][6]
10. **Spacing from tracking and a small kerning table only.** Glyphs have no side bearings in the bitmap. A pair is
    kerned by -1 only where the facing sides leave a hole the tracking cannot close (LT, LV, LY, TJ, T., P., F.);
    the review checks that no kerned or used pair touches, not even diagonally. [7]
11. **Word space: the gap between words is about one letter wide** (A and B 5 px, C 6 px): wider than the letter
    gap so words separate, narrower than a letter so a label reads as one phrase.
12. **Digit gap about half the stem; unit gap one more.** Large digits 3 px apart, medium 2 px; a unit starts 3 px
    after its number. The number stays one group and the unit is attached but distinct.
13. **Units on the numeral's baseline, in one column.** RPM, W and SAFE start on one column at the right margin
    side; the number fields are right-aligned to 3 px before it. The current units sit 10 rows into a 15-row digit
    and their gap depends on the value; here every unit has the same gap and the same baseline as its number.
14. **One grid for margins, captions and status marks.** Outer margins 2 px (content from column 2 to before column
    125). Caption band: rows 1-7, the caption at the left margin, the status marks on the same cap height and
    right-aligned to the right margin (rune 5 x 7, bolt 4 x 7, battery 12 x 7 plus a nub, the check on the caption's
    baseline). Body: from the level's top to the baseline.
15. **Size hierarchy: one primary value.** Level 42-44 px; cadence and power 18-19 px, so two of them and a 6-px
    gap make exactly the level's height and the two columns share the top and the baseline; labels and units 7 px.
16. **A long caption wins.** "CONNECTED" is shown next to the check only when it clears the caption by a word space;
    otherwise the check alone (this is a proposal: see the questions at the end).

## The three options

| | A Geometric | B Grotesk | C Bold display |
|---|---|---|---|
| Large (level) | 22 x 42, stems 5/5 | 22 x 44, stems 5/4 | 21 x 44, stems 6/5, slab foot on 1 |
| Medium (cadence, power) | 11 x 18, stems 3/3 | 11 x 19, stems 3/2 | 12 x 19, stems 4/3 |
| Caption | 5 x 7, 1-px stems, slashed zero | 4 x 7 condensed, 1-px stems; O wider than 0 | 6 x 7, 2-px verticals, 1-px horizontals; O wider than 0 |
| Rounds | squares with a 45-degree cut corner | superellipse, open apertures | squares with a small round corner |
| Character | technical, calm, even; matches the chamfered battery and box | the most typographic: softer, narrower, lighter | heaviest, made for Dim; tightest layout |
| Gap level to metrics (prompt box) | 10 px (8) | 14 px (12) | 7 px (5) |
| "CONNECTED" next to "LEVEL?" | fits | fits | does not fit: check alone |

### Layout grid per option (design-area pixels)

| | A | B | C |
|---|---|---|---|
| Caption | x 2, rows 1-7 | same | same |
| Level | x 2, rows 19-60, cells 25 apart | x 2, rows 17-60, cells 25 apart | x 2, rows 17-60, cells 24 apart |
| Prompt box | x 0, rows 16-62, digits + 2 px each side, corners cut 2-1 | rows 14-62 | rows 14-62 |
| Cadence / power cells | x 59, 72, 85 (right edge 96) | x 63, 76, 89 (100) | x 54, 68, 82 (94) |
| Cadence rows / power rows | 19-36 / 43-60 | 17-35 / 42-60 | 17-35 / 42-60 |
| Unit column | x 99 | x 103 | x 97 |
| Status marks | battery x 112-124, the rune 3 px left of it | same | same |
| Info | labels x 2, values x 33, tops 18, 30, 42, 54 | values x 29 | values x 37 |

LOW BATTERY: the percent in the large numerals at the level's place, "%" on the baseline 3 px after it, a 28 x 14
battery right-aligned and centred on the numerals (its outline 1 px in A and B, 2 px in C). UPDATE IN: the
seconds in the large numerals at the level's place. The boot wordmark and the celebration stay as they are: no new
face improves the wordmark enough to redraw it.

## Self-review

`python3 tools/fw/type_preview.py --check` checks every option (the round-pen set it replaced was checked the same way
before it was removed; its findings are kept below for the record):

- no spurs (a lit pixel with at most one lit neighbour) and one connected part per digit;
- vertical stems on the glyph's edges all of the face's stem width;
- no dark gap under 2 px between strokes inside the glyph (a gap that fills in at Dim);
- digits tabular per face, caption glyphs rectangles of 7 rows;
- no used or kerned caption pair touching, diagonally included.

All three options pass. The current set has 27 findings (large: stems of 5 and 6, 1-px gaps at the joints of 1, 3,
5, 6, 8, 9; medium: spurs on 2, 3, 5, 6, 7, 8, 9).

Fixes made during the review: the flags of 1 (a 1-px gap between flag and stem; now a 2-px step), the joints of 2
(a 1-px nick where the diagonal meets the base: a fillet), the waist of 3 and 8 and the bowl joints of 6 and 9 in
B and C (1-px nicks: filled), the medium 1 (its flag had been lost), the medium 3, 5, 6, 8, 9 of A (redrawn with a
flat middle bar), and the right stem of the large 4 (raised from 30 % to 20 % of the height so the open 4 does not
read as L with a post).

## Flash budget

Bytes of the glyph tables as `gen_screen_glyphs.emit_face` lays them out (packed rows, widths, 16-bit offsets,
characters); large, medium and caption faces only (icons, the wordmark and the celebration are unchanged):

| | bytes | vs current |
|---|---|---|
| current (22 x 39, 10 x 15, 3 x 5) | 2110 | |
| A | 2354 | +244 |
| B | 2442 | +332 |
| C | 2442 | +332 |

## Recommendation

**A, Geometric.** Its integer monoline stems (5, 3, 1) and chamfered rounds are the most even at one bit: every
round is the same cut, there is no curve to stair-step, so it fixes exactly what looks lumpy today. It leaves the
most room on the ride screen (10 px between the level and the metrics, "CONNECTED" fits next to "LEVEL?"), its
5 x 7 captions have 3-px counters that stay open at Dim, and its corners match the battery and the prompt box. If
the panel at Dim still looks too thin on the bike, C's weights can be applied to A's shapes (the medium stems from 3
to 4 px) at the cost of horizontal room. B is the most elegant, but its 2-px medium horizontals and condensed 1-px
captions are the lightest of the three at Dim.

## Questions for the owner

1. Which option (A recommended)?
2. "CONNECTED" next to a long caption ("CHECK LEVEL", and "LEVEL?" in C): the check alone, as proposed, or another
   place for the word?
3. A firmware version of the full 15 characters does not fit the Info line in C's 6-px caption (A and B fit). Cut
   it, or accept C only with a shorter version string?

## Sources

1. Microsoft, TrueType hinting: <https://learn.microsoft.com/en-us/typography/truetype/hinting> (stem weights even,
   space between strokes controlled, or glyphs turn into blobs).
2. Apple, TrueType Reference Manual, Instructing Fonts:
   <https://developer.apple.com/fonts/TrueType-Reference-Manual/RM03/Chap3.html> (stems even within a glyph and
   breaking at the same size across similar glyphs).
3. Type Network, Bitcount Grid: <https://typenetwork.com/articles/bitcount-grid>, and A new era in bitmap type:
   <https://typenetwork.com/articles/a-new-era-in-bitmap-type> (5 x 7 grid, pixels thin enough to leave room in the
   counters).
4. data.europa.eu, Fonts for numbers: <https://data.europa.eu/apps/data-visualisation-guide/fonts-for-numbers>
   (tabular figures for numbers that line up or change).
5. Practical Typography, Letterspacing: <https://practicaltypography.com/letterspacing.html> (5-12 % extra for
   capitals, most important at small sizes).
6. Google Fonts Knowledge, Tracking: <https://fonts.google.com/knowledge/glossary/tracking_letter_spacing> (large caps
   need no tracking, small caps do).
7. Pixel Font Converter help (yal.cc): <https://yal.cc/tools/pixel-font/help/> (kerning pairs in whole pixels).
