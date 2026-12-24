/**
 * Recibe los cierres inesperados de Aula 122 y pone uno por renglón en esta hoja.
 * Se pega en Extensiones › Apps Script de la hoja y se implementa como aplicación web.
 *
 * El renglón de abajo limita el permiso: este código solo puede tocar esta hoja, nada más de la cuenta.
 * @OnlyCurrentDoc
 */

var TITULOS = ['Llegó', 'Día del cierre', 'Aula', 'macOS', 'Mac', 'Memoria (GB)', 'Dónde falló', 'Fallo', 'Segundos abierta', 'Reporte', 'Detalle'];
var TOPE_POR_DIA = 300;     // la dirección es pública: que nadie pueda llenar la hoja
var TOPE_DE_LETRAS = 45000; // en una celda caben 50 000

function doPost(e) {
  var texto = e && e.postData ? String(e.postData.contents || '') : '';
  if (!texto || texto.length > TOPE_DE_LETRAS) return responder('no se entiende');
  var r;
  try { r = JSON.parse(texto); } catch (error) { return responder('no se entiende'); }
  if (!r || r.formato !== 1 || !/^[0-9a-f-]{36}$/.test(String(r.reporte)) || !Array.isArray(r.pasos)) return responder('no se entiende');

  var turno = LockService.getScriptLock();
  if (!turno.tryLock(10000)) return responder('ocupado');
  try {
    var hoja = SpreadsheetApp.getActiveSpreadsheet().getSheets()[0];
    if (hoja.getLastRow() === 0) {
      hoja.appendRow(TITULOS);
      hoja.setFrozenRows(1);
    }
    // Si la respuesta se perdió en el camino, Aula lo manda otra vez: no se repite.
    var filas = hoja.getLastRow() - 1;
    if (filas > 0) {
      var vistos = hoja.getRange(2, TITULOS.indexOf('Reporte') + 1, filas, 1).getValues();
      for (var i = 0; i < vistos.length; i++) if (vistos[i][0] === r.reporte) return responder('recibido');
    }
    var notas = PropertiesService.getScriptProperties();
    var hoy = 'n-' + Utilities.formatDate(new Date(), 'America/Mexico_City', 'yyyy-MM-dd');
    var van = Number(notas.getProperty(hoy) || 0);
    if (van >= TOPE_POR_DIA) return responder('lleno por hoy'); // Aula lo guarda e insiste después
    if (van === 0) notas.deleteAllProperties();
    notas.setProperty(hoy, String(van + 1));
    hoja.appendRow([new Date(), celda(r.dia), celda(r.aula), celda(r.macos), celda(r.mac), numero(r.memoria_gb), celda(donde(r.pasos)),
                    celda([r.fallo, r.senal, r.motivo].filter(Boolean).join(' · ')), numero(r.segundos_abierta), r.reporte, celda(texto)]);
    SpreadsheetApp.flush();
    return responder('recibido');
  } finally {
    turno.releaseLock();
  }
}

/** La primera función de Aula en el camino: por ahí se empieza a buscar. */
function donde(pasos) {
  for (var i = 0; i < pasos.length; i++) {
    var p = pasos[i];
    if (p && p.parte === 'Aula122' && p.funcion && p.funcion !== 'main') return p.funcion;
  }
  return pasos[0] ? [pasos[0].parte, pasos[0].funcion].filter(Boolean).join(' · ') : '';
}

/** Siempre como texto: lo que empiece con = + - @ la hoja lo tomaría por una fórmula. */
function celda(valor) {
  return valor === undefined || valor === null || valor === '' ? '' : "'" + String(valor).slice(0, TOPE_DE_LETRAS);
}

function numero(valor) {
  return typeof valor === 'number' && isFinite(valor) ? valor : '';
}

function responder(texto) {
  return ContentService.createTextOutput(texto);
}
