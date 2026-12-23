#!/bin/zsh
# Compila Aula 122 y arma un paquete que no depende de nada de esta Mac: Qt, la línea de comandos y el lector de PDF van adentro.
#   scripts/empacar.sh "<ruta>/Aula 122.app"
# Lo usan scripts/instalar.sh (la copia del autor) y scripts/instalador-mac.sh (la de otras Macs): las dos llevan lo mismo.
set -euo pipefail
raiz="${0:A:h:h}"
build="$raiz/build-release"
paquete="${1:?Falta la ruta del paquete}"
[[ "${paquete:e}" == app && ! -e "$paquete" ]] || { echo "Tiene que ser un .app que no exista todavía: $paquete" >&2; exit 1; }

cmake -S "$raiz" -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix)" >/dev/null
cmake --build "$build" --target Aula122 aula_cli -j 8

cp -R "$build/Aula122.app" "$paquete"
# La línea de comandos viaja dentro del paquete (usa el mismo Qt); scripts/instalar.sh la enlaza en ~/.local/bin.
cp "$build/aula" "$paquete/Contents/MacOS/aula"
adentro=(-executable="$paquete/Contents/MacOS/aula")
# pdftotext (poppler, GPL como Aula) lee la sangría de los guiones en PDF. En una Mac sin Homebrew no existe: va adentro.
lector="$(brew --prefix poppler 2>/dev/null)/bin/pdftotext"
if [[ -x "$lector" ]]; then
    cp "$lector" "$paquete/Contents/MacOS/pdftotext"
    chmod u+w "$paquete/Contents/MacOS/pdftotext"
    adentro+=(-executable="$paquete/Contents/MacOS/pdftotext")
else
    echo "Sin poppler (brew install poppler): los PDF se importarán sin su sangría." >&2
fi
# macdeployqt mete Qt dentro del paquete. Avisa de QtVirtualKeyboard (un complemento de
# teclado en pantalla que Aula no usa): aligerar.sh lo quita.
macdeployqt "$paquete" $adentro >/dev/null 2>&1 || true
# Algunas bibliotecas de Homebrew se piden entre sí por @rpath, que solo se resuelve en su carpeta de origen, y macdeployqt
# las deja así: el lector de PDF no abría. Se apuntan a donde quedaron dentro del paquete.
for pieza in "$paquete"/Contents/Frameworks/*.dylib(N) "$paquete"/Contents/PlugIns/**/*.dylib(N) "$paquete"/Contents/MacOS/*(N); do
    if [[ "${pieza:h:t}" == Frameworks ]]; then # su propio nombre también
        chmod u+w "$pieza"
        install_name_tool -id "@executable_path/../Frameworks/${pieza:t}" "$pieza" 2>/dev/null
    fi
    for pide in ${(f)"$(otool -L "$pieza" | sed -nE 's#^[[:space:]]+@rpath/([^ /]+\.dylib) \(.*#\1#p')"}; do
        [[ "$pide" != "${pieza:t}" && -f "$paquete/Contents/Frameworks/$pide" ]] || continue
        chmod u+w "$pieza"
        install_name_tool -change "@rpath/$pide" "@executable_path/../Frameworks/$pide" "$pieza" 2>/dev/null
    done
done
# Fuera lo que Aula no usa. Si la copia aligerada no pasa su prueba, no sirve.
"$raiz/scripts/aligerar.sh" "$paquete"

# Qué macOS pide de verdad: el del programa compilado. Con un número menor, una Mac vieja lo abriría y se cerraría sin decir por qué.
pide="$(vtool -show-build "$paquete/Contents/MacOS/Aula122" | awk '/minos/ {print $2; exit}')"
plutil -replace LSMinimumSystemVersion -string "$pide" "$paquete/Contents/Info.plist"

# Nada puede quedar apuntando a Homebrew: aquí funcionaría y en otra Mac no abriría.
fuera="$(find "$paquete/Contents" -type f \( -perm -u+x -o -name '*.dylib' \) -print0 | xargs -0 otool -L 2>/dev/null | grep -E '^[[:space:]]+(/opt/homebrew|/usr/local)' | sort -u || true)"
[[ -z "$fuera" ]] || { echo "El paquete todavía depende de esta Mac:" >&2; echo "$fuera" >&2; exit 1; }

# Y toda biblioteca que alguien de adentro pida tiene que estar adentro.
falta=""
for pieza in "$paquete"/Contents/Frameworks/*.dylib(N) "$paquete"/Contents/PlugIns/**/*.dylib(N) "$paquete"/Contents/MacOS/*(N); do
    for busca in ${(f)"$(otool -L "$pieza" | sed -nE 's#^[[:space:]]+(@[^ ]+\.dylib) \(.*#\1#p')"}; do
        [[ "${busca:t}" == "${pieza:t}" ]] && continue
        [[ "$busca" != @rpath/* && -f "$paquete/Contents/Frameworks/${busca:t}" ]] || falta+="${pieza:t} pide $busca"$'\n'
    done
done
[[ -z "$falta" ]] || { echo "Al paquete le faltan bibliotecas:" >&2; echo "$falta" >&2; exit 1; }

# La firma: macOS recuerda el permiso de Documentos por firma. Con la firma "ad hoc" cada
# instalación es otra app para él y vuelve a preguntar; con el certificado propio de Aula
# (en el llavero, ver scripts/crear-certificado.sh) lo recuerda para siempre.
identidad="Aula 122 (Diez50)"
if ! security find-identity -p codesigning 2>/dev/null | grep -q "$identidad"; then
    echo "Sin el certificado «$identidad»: firma ad hoc (macOS volverá a pedir acceso)." >&2
    identidad="-"
fi
codesign --force --deep --sign "$identidad" "$paquete"
codesign --verify --deep --strict "$paquete"
echo "Pide macOS $pide o más nuevo."
