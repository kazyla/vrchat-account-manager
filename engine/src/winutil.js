'use strict';
/**
 * Utilitaires Windows via PowerShell : presse-papiers « discret », liste des écrans, activation de fenêtre.
 * Les secrets sont transmis à PowerShell par l'entrée standard (en base64), jamais dans la ligne de commande
 * (qui serait visible dans la liste des processus).
 */
const { spawn } = require('child_process');

function runPowerShell(script, { stdin = null, timeout = 15000 } = {}) {
  return new Promise((resolve, reject) => {
    const encoded = Buffer.from("$ErrorActionPreference='Stop'\n" + script, 'utf16le').toString('base64');
    const p = spawn(
      'powershell.exe',
      ['-NoProfile', '-NonInteractive', '-STA', '-ExecutionPolicy', 'Bypass', '-EncodedCommand', encoded],
      { windowsHide: true }
    );
    let out = '';
    let err = '';
    const timer = setTimeout(() => {
      p.kill();
      reject(new Error('PowerShell : délai dépassé'));
    }, timeout);
    p.stdout.on('data', (d) => (out += d));
    p.stderr.on('data', (d) => (err += d));
    p.stdin.on('error', () => {});
    p.on('error', (e) => {
      clearTimeout(timer);
      reject(e);
    });
    p.on('close', (code) => {
      clearTimeout(timer);
      if (code === 0) resolve(out);
      else reject(new Error((err || `PowerShell a échoué (code ${code})`).replace(/#< CLIXML[\s\S]*/, '').trim().slice(0, 200) || `code ${code}`));
    });
    if (stdin !== null) p.stdin.write(stdin);
    p.stdin.end();
  });
}

const SET_CLIPBOARD = `
Add-Type -AssemblyName System.Windows.Forms
$b = [Console]::In.ReadLine()
$t = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($b))
$d = New-Object System.Windows.Forms.DataObject
$d.SetText($t, [System.Windows.Forms.TextDataFormat]::UnicodeText)
# Demande à Windows de NE PAS conserver cette valeur dans l'historique du presse-papiers (Win+V) ni dans le cloud.
$zero = [byte[]](0,0,0,0)
$d.SetData('CanIncludeInClipboardHistory', [System.IO.MemoryStream]::new($zero))
$d.SetData('CanUploadToCloudClipboard', [System.IO.MemoryStream]::new($zero))
$d.SetData('ExcludeClipboardContentFromMonitorProcessing', [System.IO.MemoryStream]::new($zero))
[System.Windows.Forms.Clipboard]::SetDataObject($d, $true, 10, 100)
`;

// --- Assistant PowerShell persistant : évite ~0,5 s de démarrage à chaque collage ---
const HELPER_SCRIPT = `
Add-Type -AssemblyName System.Windows.Forms
$zero = [byte[]](0,0,0,0)
Write-Output 'READY'
while ($true) {
  $line = [Console]::In.ReadLine()
  if ($null -eq $line -or $line -eq 'QUIT') { break }
  try {
    if ($line.StartsWith('SET ')) {
      $t = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($line.Substring(4)))
      $d = New-Object System.Windows.Forms.DataObject
      $d.SetText($t, [System.Windows.Forms.TextDataFormat]::UnicodeText)
      $d.SetData('CanIncludeInClipboardHistory', [System.IO.MemoryStream]::new($zero))
      $d.SetData('CanUploadToCloudClipboard', [System.IO.MemoryStream]::new($zero))
      $d.SetData('ExcludeClipboardContentFromMonitorProcessing', [System.IO.MemoryStream]::new($zero))
      [System.Windows.Forms.Clipboard]::SetDataObject($d, $true, 10, 100)
      Write-Output 'OK'
    } elseif ($line -eq 'CLEAR') {
      [System.Windows.Forms.Clipboard]::Clear()
      Write-Output 'OK'
    } else {
      Write-Output 'ERR commande inconnue'
    }
  } catch {
    Write-Output ('ERR ' + $_.Exception.Message.Replace([string][char]13, ' ').Replace([string][char]10, ' '))
  }
}
`;

let helper = null; // { proc, queue: [{resolve, reject}], buffer, ready }
let helperPromise = null; // démarrage en cours ou terminé (évite de lancer deux assistants)
let clearTimer = null;

function startHelper() {
  return new Promise((resolve, reject) => {
    const encoded = Buffer.from("$ErrorActionPreference='Stop'\n" + HELPER_SCRIPT, 'utf16le').toString('base64');
    const proc = spawn(
      'powershell.exe',
      ['-NoProfile', '-NonInteractive', '-STA', '-ExecutionPolicy', 'Bypass', '-EncodedCommand', encoded],
      { windowsHide: true }
    );
    const h = { proc, queue: [], buffer: '', ready: false };
    const fail = (err) => {
      const pending = h.queue.splice(0);
      pending.forEach((q) => q.reject(err));
      if (helper === h) {
        helper = null;
        helperPromise = null;
      }
      if (!h.ready) reject(err);
    };
    const timer = setTimeout(() => {
      proc.kill();
      fail(new Error('assistant PowerShell : délai de démarrage dépassé'));
    }, 10000);
    proc.stdout.on('data', (chunk) => {
      h.buffer += chunk;
      let i;
      while ((i = h.buffer.indexOf('\n')) !== -1) {
        const line = h.buffer.slice(0, i).trim();
        h.buffer = h.buffer.slice(i + 1);
        if (!h.ready) {
          if (line === 'READY') {
            h.ready = true;
            clearTimeout(timer);
            resolve(h);
          }
          continue;
        }
        const q = h.queue.shift();
        if (!q) continue;
        if (line === 'OK') q.resolve();
        else q.reject(new Error(line.replace(/^ERR /, '') || 'erreur PowerShell'));
      }
    });
    proc.stdin.on('error', () => {});
    proc.on('error', (e) => {
      clearTimeout(timer);
      fail(e);
    });
    proc.on('close', () => {
      clearTimeout(timer);
      fail(new Error('assistant PowerShell arrêté'));
    });
  });
}

function getHelper() {
  if (!helperPromise) {
    helperPromise = startHelper().then((h) => ((helper = h), h)).catch((e) => {
      helperPromise = null;
      throw e;
    });
  }
  return helperPromise;
}

/** Démarre l'assistant à l'avance (~0,5 s) pour que le premier collage soit instantané. */
function warmClipboardHelper() {
  getHelper().catch(() => {});
}

async function helperCommand(command) {
  const h = await getHelper();
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error('assistant PowerShell : pas de réponse')), 5000);
    h.queue.push({
      resolve: () => (clearTimeout(timer), resolve()),
      reject: (e) => (clearTimeout(timer), reject(e)),
    });
    h.proc.stdin.write(command + '\n');
  });
}

/** Arrête l'assistant persistant (fin de séquence) en vidant d'abord le presse-papiers. */
function closeClipboardHelper() {
  clearTimeout(clearTimer);
  clearTimer = null;
  if (!helper) {
    helperPromise = null;
    return;
  }
  const h = helper;
  helper = null;
  helperPromise = null;
  try {
    h.proc.stdin.write('CLEAR\nQUIT\n');
    h.proc.stdin.end();
  } catch {
    /* déjà fermé */
  }
  setTimeout(() => h.proc.kill(), 1500).unref();
}

/** Place `text` dans le presse-papiers (hors historique Windows). */
async function setClipboardSecret(text) {
  clearTimeout(clearTimer); // un vidage programmé n'a plus lieu d'être : la nouvelle valeur remplace l'ancienne
  clearTimer = null;
  const b64 = Buffer.from(String(text), 'utf8').toString('base64');
  try {
    await helperCommand('SET ' + b64);
  } catch (e) {
    // Repli : processus PowerShell à usage unique (plus lent mais indépendant).
    closeClipboardHelper();
    await runPowerShell(SET_CLIPBOARD, { stdin: b64 + '\n' });
  }
}

async function clearClipboard() {
  try {
    await helperCommand('CLEAR');
  } catch {
    closeClipboardHelper();
    await runPowerShell('Add-Type -AssemblyName System.Windows.Forms\n[System.Windows.Forms.Clipboard]::Clear()');
  }
}

/**
 * Vide le presse-papiers sans bloquer : quelques dizaines de ms après le collage (le temps que le jeu lise
 * la valeur à l'image suivante). Annulé si une nouvelle valeur est placée entre-temps.
 */
function clearClipboardSoon(ms = 100) {
  clearTimeout(clearTimer);
  clearTimer = setTimeout(() => {
    clearTimer = null;
    clearClipboard().catch(() => {});
  }, ms);
}

/** Liste des écrans : [{ index, name, primary, x, y, w, h }] */
async function listScreens() {
  const out = await runPowerShell(`
Add-Type -AssemblyName System.Windows.Forms
[System.Windows.Forms.Screen]::AllScreens | ForEach-Object { '{0}|{1}|{2}|{3}|{4}|{5}' -f $_.DeviceName,$_.Primary,$_.Bounds.X,$_.Bounds.Y,$_.Bounds.Width,$_.Bounds.Height }
`);
  return out
    .split(/\r?\n/)
    .filter(Boolean)
    .map((line, index) => {
      const [name, primary, x, y, w, h] = line.split('|');
      return { index, name, primary: primary === 'True', x: +x, y: +y, w: +w, h: +h };
    });
}

/** Repli pour mettre une fenêtre au premier plan par son titre. */
async function activateWindow(title) {
  const safe = String(title).replace(/[^\p{L}\p{N} ._-]/gu, '');
  await runPowerShell(`$ws = New-Object -ComObject WScript.Shell\nif (-not $ws.AppActivate('${safe}')) { exit 2 }`);
}

module.exports = { setClipboardSecret, clearClipboard, clearClipboardSoon, warmClipboardHelper, closeClipboardHelper, listScreens, activateWindow };
