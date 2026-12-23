# Fonts for translated instrument-cluster labels

FULLMAP ships only pre-shaped alpha masks. The original font files are build
inputs, and the matching OFL notices accompany the masks in the tool package.

Use Python with fontTools and Pillow built with RAQM. Download these fonts from
the same commit of the Google Fonts repository, then save them to a temporary
directory under the names in the table.

Source commit [ba5b6e57f9ba58c967fbe54dafb5eaa12fcc77c9](https://github.com/google/fonts/tree/ba5b6e57f9ba58c967fbe54dafb5eaa12fcc77c9/ofl).

| Local file | Path at the pinned commit |
| --- | --- |
| `base.ttf` | `ofl/notosans/NotoSans[wdth,wght].ttf` |
| `ar.ttf` | `ofl/notosansarabic/NotoSansArabic[wdth,wght].ttf` |
| `he.ttf` | `ofl/notosanshebrew/NotoSansHebrew[wdth,wght].ttf` |
| `hi.ttf` | `ofl/notosansdevanagari/NotoSansDevanagari[wdth,wght].ttf` |
| `ja.ttf` | `ofl/notosansjp/NotoSansJP[wght].ttf` |
| `zh-CN.ttf` | `ofl/notosanssc/NotoSansSC[wght].ttf` |
| `zh-TW.ttf` | `ofl/notosanstc/NotoSansTC[wght].ttf` |

From `native/fullmap-map`, run `python3 tools/gen_locale_cards.py /path/to/fonts`.
The existing generated header is sufficient for normal native builds and needs
no font files or shaping libraries. Standard numeric runs and map geometry
use the existing renderer. Navigation and media strings supplied by the phone
continue to use its existing text handling.
