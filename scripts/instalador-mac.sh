#!/bin/zsh
# Hace el instalador de Aula 122 para otras Macs: instalador/Aula 122 <versión>.dmg. No toca la copia instalada en esta Mac.
#   scripts/instalador-mac.sh [--acomodar]
# La ventana (dónde va cada icono) está guardada en resources/instalador-ventana.DS_Store: --acomodar la rehace con el Finder,
# que pide permiso la primera vez. Hace falta solo si cambian el fondo, el nombre del disco o el lugar de los iconos.
set -euo pipefail
raiz="${0:A:h:h}"
cd "$raiz"
disco="Aula 122" # sin la versión: el fondo guardado busca el disco por este nombre
ventana="$raiz/resources/instalador-ventana.DS_Store"
acomodar=0
[[ "${1:-}" == --acomodar ]] && acomodar=1
[[ -f "$ventana" ]] || acomodar=1
version="$(sed -nE 's/^project\(Aula122 VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' CMakeLists.txt)"
[[ ! -e "/Volumes/$disco" ]] || { echo "Ya hay un disco «$disco» abierto: expúlsalo primero." >&2; exit 1; }

temporal="$(mktemp -d)"
montado=""
trap '[[ -z "$montado" ]] || hdiutil detach "$montado" -quiet -force || true; rm -rf "$temporal"' EXIT
contenido="$temporal/contenido"
mkdir -p "$contenido/.fondo"
"$raiz/scripts/empacar.sh" "$contenido/Aula 122.app"
pide="$(plutil -extract LSMinimumSystemVersion raw "$contenido/Aula 122.app/Contents/Info.plist")"
ln -s /Applications "$contenido/Aplicaciones"
sed -e "s/@VERSION@/$version/" -e "s/@MACOS@/${pide%.0}/" resources/instalador-leeme.txt > "$contenido/Léeme.txt"
cp resources/instalador-fondo.png "$contenido/.fondo/fondo.png"
(( acomodar )) || cp "$ventana" "$contenido/.DS_Store"

# Primero un disco que se puede escribir, para ponerle su icono; al final, comprimido y de solo lectura.
hdiutil create -quiet -srcfolder "$contenido" -volname "$disco" -fs HFS+ -format UDRW -size "$(( $(du -sm "$contenido" | cut -f1) + 30 ))m" "$temporal/abierto.dmg"
montado="$(hdiutil attach "$temporal/abierto.dmg" -nobrowse -noautoopen -readwrite | sed -nE 's#.*(/Volumes/.*)#\1#p')"
cp resources/instalador.icns "$montado/.VolumeIcon.icns" # aquí y no antes: `hdiutil create` se lo salta
xcrun SetFile -a C "$montado"
if (( acomodar )); then
    osascript - "$disco" <<'AS'
on run argv
    tell application "Finder"
        tell disk (item 1 of argv)
            open
            delay 2
            set v to container window
            set current view of v to icon view
            set toolbar visible of v to false
            set statusbar visible of v to false
            set pathbar visible of v to false
            set o to icon view options of v
            set arrangement of o to not arranged
            set icon size of o to 104
            set text size of o to 13
            set background picture of o to file ".fondo:fondo.png"
            set position of item "Aula 122.app" to {165, 200}
            set position of item "Aplicaciones" to {495, 200}
            set position of item "Léeme.txt" to {330, 380}
            update without registering applications
            delay 1
            set bounds of v to {200, 140, 860, 668}
            delay 2
            close
        end tell
    end tell
end run
AS
    for vez in {1..15}; do # el Finder lo escribe cuando quiere
        sync; sleep 1
        grep -aq WindowBounds "$montado/.DS_Store" 2>/dev/null && break
    done
    # El Finder guarda el lugar de los iconos pero no el tamaño que se le pide a la ventana: se escribe aquí, con las mismas letras.
    python3 -I - "$montado/.DS_Store" "$ventana" <<'PY'
import re, sys
datos = open(sys.argv[1], "rb").read()
datos, veces = re.subn(rb"\{\{\d{3}, \d{3}\}, \{\d{3}, \d{3}\}\}", b"{{200, 240}, {660, 528}}", datos)
if not veces:
    sys.exit("El acomodo de la ventana no trae su tamaño: vuelve a correr --acomodar.")
open(sys.argv[2], "wb").write(datos)
PY
    cp "$ventana" "$montado/.DS_Store"
fi
hdiutil detach "$montado" -quiet
montado=""

mkdir -p "$raiz/instalador"
salida="$raiz/instalador/Aula 122 $version.dmg"
hdiutil convert "$temporal/abierto.dmg" -quiet -format ULFO -o "$temporal/final.dmg"
hdiutil verify -quiet "$temporal/final.dmg"
mv -f "$temporal/final.dmg" "$salida"
echo "Instalador: $salida ($(du -m "$salida" | cut -f1) MB)"
