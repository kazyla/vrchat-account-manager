'use strict';
/**
 * Prépare un .exe Windows après injection : sous-système « fenêtre » (aucune console noire) et retrait de la
 * signature d'origine de node.exe (devenue invalide une fois le code ajouté).
 * Usage : node tools/patch-pe.js <fichier.exe> [--console]
 */
const fs = require('fs');
const file = process.argv[2];
const keepConsole = process.argv.includes('--console');
let buf = fs.readFileSync(file);
if (buf.readUInt16LE(0) !== 0x5a4d) throw new Error('Pas un exécutable Windows (MZ).');
const pe = buf.readUInt32LE(0x3c);
if (buf.readUInt32LE(pe) !== 0x4550) throw new Error('Signature PE introuvable.');
const opt = pe + 24;
if (buf.readUInt16LE(opt) !== 0x20b) throw new Error('Format PE32+ (64 bits) attendu.');
buf.writeUInt16LE(keepConsole ? 3 : 2, opt + 68); // Subsystem : 2 = fenêtre, 3 = console
buf.writeUInt32LE(0, opt + 64); // somme de contrôle (non vérifiée pour un .exe)
const sec = opt + 112 + 4 * 8; // entrée « Certificate Table »
const certOff = buf.readUInt32LE(sec);
const certSize = buf.readUInt32LE(sec + 4);
if (certOff && certSize) {
  buf.writeUInt32LE(0, sec);
  buf.writeUInt32LE(0, sec + 4);
  if (certOff + certSize >= buf.length) buf = buf.subarray(0, certOff);
}
fs.writeFileSync(file, buf);
console.log(`${file} : sous-système ${keepConsole ? 'console' : 'fenêtre'}, signature ${certOff ? 'retirée' : 'absente'}`);
