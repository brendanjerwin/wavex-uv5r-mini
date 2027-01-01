// loads the tool's modules into this Node process (they attach to globalThis.WX as in the page)
const fs = require("fs"), path = require("path"), vm = require("vm");
module.exports = function load(mods = ["mini", "proto", "ext", "zones", "pics", "themes", "plan", "edit", "csv", "presets", "store"]) {
  globalThis.WX = globalThis.WX || {};
  for (const m of mods) vm.runInThisContext(fs.readFileSync(path.join(__dirname, "..", "src", m + ".js"), "utf8"), { filename: m + ".js" });
  return globalThis.WX;
};
