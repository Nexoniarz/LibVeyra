/* See ua_sheet.h */
#include "ua_sheet.h"

namespace veyra::css {

const char *ua_sheet_source()
{
    return R"CSS(
html, address, blockquote, body, center, dialog, div, figure, figcaption, footer, form, header, hr, legend,
listing, main, p, plaintext, pre, search, xmp, article, aside, h1, h2, h3, h4, h5, h6, hgroup, nav, section,
dir, dd, dl, dt, menu, ol, ul, details, summary, fieldset, optgroup, option, li { display: block; }
li { display: list-item; }
head, link, meta, script, style, title, base, area, datalist, noembed, noframes, param, template, rp { display: none; }
table { display: table; }
caption { display: table-caption; }
colgroup { display: table-column-group; }
col { display: table-column; }
thead { display: table-header-group; }
tbody { display: table-row-group; }
tfoot { display: table-footer-group; }
tr { display: table-row; }
td, th { display: table-cell; }
input, select, button, textarea, meter, progress { display: inline-block; }
img, video, canvas, svg, iframe, embed, object { display: inline; }
ruby { display: ruby; }
rt { display: ruby-text; }
[hidden] { display: none; }

html { color: canvastext; background-color: canvas; }
body { margin: 8px; }
p, dl, multicol { margin-block: 1em; }
blockquote, figure { margin-block: 1em; margin-inline: 40px; }
address, cite, dfn, em, i, var { font-style: italic; }
h1 { margin-block: 0.67em; font-size: 2em; font-weight: bold; }
h2 { margin-block: 0.83em; font-size: 1.5em; font-weight: bold; }
h3 { margin-block: 1em; font-size: 1.17em; font-weight: bold; }
h4 { margin-block: 1.33em; font-size: 1em; font-weight: bold; }
h5 { margin-block: 1.67em; font-size: 0.83em; font-weight: bold; }
h6 { margin-block: 2.33em; font-size: 0.67em; font-weight: bold; }
b, strong, th { font-weight: bold; }
th { text-align: center; }
small { font-size: smaller; }
big { font-size: larger; }
sub { vertical-align: sub; font-size: smaller; }
sup { vertical-align: super; font-size: smaller; }
u, ins { text-decoration: underline; }
s, strike, del { text-decoration: line-through; }
mark { background-color: yellow; color: black; }
code, kbd, samp, tt, pre, listing, plaintext, xmp { font-family: monospace; }
pre, listing, plaintext, xmp { white-space: pre; margin-block: 1em; }
abbr[title], acronym[title] { text-decoration: underline dotted; }
hr { color: gray; border-style: inset; border-width: 1px; margin-block: 0.5em; margin-inline: auto; overflow: hidden; }
center { text-align: center; }

a:link { color: #0000ee; text-decoration: underline; cursor: pointer; }
a:visited { color: #551a8b; text-decoration: underline; cursor: pointer; }
a:link:active { color: #ff0000; }
:focus-visible { outline: auto 1px; }

ul, ol, dir, menu { margin-block: 1em; padding-inline-start: 40px; }
ul { list-style-type: disc; }
ol { list-style-type: decimal; }
ul ul, ol ul { list-style-type: circle; }
ul ul ul, ol ol ul, ul ol ul, ol ul ul { list-style-type: square; }
ul ul, ul ol, ol ul, ol ol { margin-block: 0; }
dd { margin-inline-start: 40px; }
li::marker { content: counter(list-item) ". "; }

table { box-sizing: border-box; border-spacing: 2px; border-collapse: separate; text-indent: initial; }
td, th { padding: 1px; }
caption { text-align: center; }
thead, tbody, tfoot, tr { vertical-align: middle; }
table, td, th { }

img { overflow-clip-margin: content-box; }
iframe { border: 2px inset; }
fieldset { margin-inline: 2px; padding-block: 0.35em 0.625em; padding-inline: 0.75em; border: 2px groove; min-inline-size: min-content; }
legend { padding-inline: 2px; }

input, select, button, textarea { font: -webkit-small-control; text-align: start; letter-spacing: normal; word-spacing: normal; text-transform: none; text-indent: 0; margin: 0em; }
input, textarea, select, button { color: fieldtext; }
input, textarea { background-color: field; border: 2px inset; padding: 1px 2px; cursor: text; }
button, input[type=button], input[type=submit], input[type=reset], select { background-color: buttonface; border: 2px outset buttonborder; padding: 1px 6px; text-align: center; cursor: default; }
textarea { white-space: pre-wrap; font-family: monospace; }
input::placeholder, textarea::placeholder { color: darkgray; }
:disabled { color: graytext; cursor: default; }
details > summary:first-of-type { display: list-item; }
dialog:not([open]) { display: none; }
dialog { position: absolute; inset-inline: 0; margin: auto; border: solid; padding: 1em; background-color: canvas; color: canvastext; width: fit-content; height: fit-content; }
dialog:modal { position: fixed; overflow: auto; inset-block: 0; max-width: calc(100% - 6px - 2em); max-height: calc(100% - 6px - 2em); }
dialog:modal::backdrop { position: fixed; inset: 0; background: rgba(0, 0, 0, 0.1); }
[popover]:not(:popover-open) { display: none; }
::selection { background-color: highlight; color: highlighttext; }
)CSS";
}

} // namespace veyra::css
