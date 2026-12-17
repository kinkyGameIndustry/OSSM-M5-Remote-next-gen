// Prints what the OSSM's live viewer shows for the fourth value, for every
// pattern and value, from the viewer's own table (SENSATION in viewer.js):
//   pattern<TAB>value<TAB>name[<TAB>shown]
// The remote's fonts are ASCII: " · " becomes ", " and "↔" becomes "<->".
//   node viewer_sensation.mjs <ossm-rs>/ossm/crates/web-telemetry/assets/viewer.js
import { readFileSync } from "node:fs";

const source = readFileSync(process.argv[2], "utf8");
const start = source.indexOf("const scaled =");
const end = source.indexOf("const sensationMeta");
if (start < 0 || end < 0) throw new Error("SENSATION table not found in viewer.js");
const SENSATION = new Function(source.slice(start, end) + "\nreturn SENSATION;")();
const ascii = text => text.replace(" · ", ", ").replace("↔", "<->");
for (const [pattern, meta] of Object.entries(SENSATION)) {
  for (let x = -100; x <= 100; x++) {
    const fields = [pattern, x, ascii(meta.name)];
    if (!meta.inert) fields.push(ascii(String(meta.value(x))));
    console.log(fields.join("\t"));
  }
}
