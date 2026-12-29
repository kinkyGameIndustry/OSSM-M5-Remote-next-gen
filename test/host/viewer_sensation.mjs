// Prints what the OSSM's live viewer shows for the fourth value, for every
// pattern and value, from the viewer's own table (SENSATION in pattern-controls.mjs):
//   pattern<TAB>value<TAB>name[<TAB>shown]
// The remote's fonts are ASCII: " · " becomes ", " and "↔" becomes "<->".
//   node viewer_sensation.mjs <ossm-rs>/ossm/crates/web-telemetry/assets/viewer.js
import { pathToFileURL } from "node:url";

const { SENSATION } = await import(new URL("./pattern-controls.mjs", pathToFileURL(process.argv[2])));
const ascii = text => text.replace(" · ", ", ").replace("↔", "<->");
for (const [pattern, meta] of Object.entries(SENSATION)) {
  for (let x = -100; x <= 100; x++) {
    const fields = [pattern, x, ascii(meta.name)];
    if (!meta.inert) fields.push(ascii(String(meta.value(x))));
    console.log(fields.join("\t"));
  }
}
