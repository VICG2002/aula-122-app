#!/bin/zsh
# Le quita a un paquete «Aula 122.app» lo que Homebrew mete de más y Aula no usa. No toca la firma: se firma después.
#   scripts/aligerar.sh "<ruta>/Aula 122.app"
#  1. Complementos: quedan la ventana, el estilo, SQLite (.starc) y los formatos de imagen de las fotos.
#  2. Bibliotecas: solo las que alguien de adentro pide (QtQuick y QtQml venían por un teclado en pantalla que no se usa).
#  3. Datos de idiomas (ICU): español, inglés y lo común. Son 32 MB con todos los idiomas del mundo.
#  4. Símbolos de depuración.
set -euo pipefail
paquete="${1:?Falta la ruta del paquete}/Contents"
[[ -d "$paquete/Frameworks" ]] || { echo "No es un paquete con Qt adentro: $1" >&2; exit 1; }
antes=$(du -sm "$paquete" | cut -f1)
trabajo="$(mktemp -d)"
trap 'rm -rf "$trabajo"' EXIT

rm -rf "$paquete/PlugIns/"{platforminputcontexts,tls,networkinformation,iconengines}(N)
for complemento in "$paquete"/PlugIns/imageformats/*.dylib(N); do
    case "${complemento:t}" in
        libqjpeg.dylib|libqgif.dylib|libqwebp.dylib|libqtiff.dylib|libqmacheif.dylib) ;;
        *) rm "$complemento" ;;
    esac
done

# Lo que se alcanza desde los programas y los complementos, siguiendo quién pide a quién.
typeset -A vistas
por_ver=("$paquete"/MacOS/*(N) "$paquete"/PlugIns/**/*.dylib(N))
while (( ${#por_ver} )); do
    archivo="${por_ver[1]}"; por_ver=("${(@)por_ver[2,-1]}")
    [[ -n "${vistas[$archivo]:-}" || ! -f "$archivo" ]] && continue
    vistas[$archivo]=1
    for pide in ${(f)"$(otool -L "$archivo" | sed -nE 's#^[[:space:]]+@[a-z_]+/(.*Frameworks/)?((\.\./)*)([^ ]+) \(.*#\4#p')"}; do
        por_ver+=("$paquete/Frameworks/$pide")
    done
done
for pieza in "$paquete"/Frameworks/*(N); do
    usada=0
    for archivo in ${(k)vistas}; do [[ "$archivo" == "$pieza" || "$archivo" == "$pieza"/* ]] && { usada=1; break; }; done
    (( usada )) || rm -rf "$pieza"
done

# Los datos de ICU viajan dentro de una biblioteca: se sacan, se les quita lo de otros idiomas y se arma otra igual.
for datos in "$paquete"/Frameworks/libicudata.*.dylib(N); do
    mayor="${${datos:t}#libicudata.}"; mayor="${mayor%%.*}"
    icu="$(brew --prefix "icu4c@$mayor" 2>/dev/null || true)"
    [[ -x "$icu/sbin/icupkg" ]] || { echo "Sin icu4c@$mayor: los datos de idiomas se quedan completos." >&2; continue; }
    nombre="icudt${mayor}l" # el archivo tiene que llamarse así: `icupkg` le pone al paquete de adentro el nombre del de salida
    mkdir -p "$trabajo/corto"
    todo="$trabajo/$nombre.dat"
    python3 -I - "$datos" "$todo" <<'PY'
import re, subprocess, sys
cargas = subprocess.run(["otool", "-l", sys.argv[1]], capture_output=True, text=True, check=True).stdout
parte = re.search(r"sectname __const\s+segname __TEXT\s+addr (\S+)\s+size (\S+)\s+offset (\d+)", cargas)
largo, desde = int(parte[2], 16), int(parte[3])
with open(sys.argv[1], "rb") as entra, open(sys.argv[2], "wb") as sale:
    entra.seek(desde)
    sale.write(entra.read(largo))
PY
    "$icu/sbin/icupkg" -l "$todo" > "$trabajo/lista"
    grep -vE '^((brkitr|coll|curr|lang|rbnf|region|unit|zone)/)?(root|es|es_419|es_ES|es_MX|es_US|en|en_US|en_US_POSIX|en_001|pool|res_index|supplementalData|tzdbNames|ucadata)\.(res|icu)$' "$trabajo/lista" \
        | grep -E '\.res$|^translit/|\.cnv$|\.spp$' \
        | grep -vE '^(ibm-5348_P100-1997|iso-8859_16-2001|ibm-912_P100-1995|ibm-923_P100-1998)\.cnv$' \
        | grep -vE '^(likelySubtags|numberingSystems|plurals|pluralRanges|metaZones|timezoneTypes|windowsZones|zoneinfo64|keyTypeData|icuver|icustd|metadata|supplementalData|genderList|dayPeriods|currencyNumericCodes|grammaticalFeatures|units)\.res$' \
        > "$trabajo/sobra.txt" || true
    "$icu/sbin/icupkg" -r "$trabajo/sobra.txt" "$todo" "$trabajo/corto/$nombre.dat"
    printf '.section __TEXT,__const\n.globl _icudt%s_dat\n.p2align 4\n_icudt%s_dat:\n.incbin "%s"\n' "$mayor" "$mayor" "$trabajo/corto/$nombre.dat" > "$trabajo/datos.s"
    minimo="$(vtool -show-build "$datos" | awk '/minos/ {print $2; exit}')"
    rutas="$(otool -D "$datos" | tail -1)"
    versiones=($(otool -L "$datos" | sed -nE '2s/.*compatibility version ([0-9.]+), current version ([0-9.]+).*/\1 \2/p'))
    clang -dynamiclib -arch "$(uname -m)" -mmacosx-version-min="${minimo:-12.0}" -install_name "$rutas" \
        -compatibility_version "${versiones[1]}" -current_version "${versiones[2]}" "$trabajo/datos.s" -o "$trabajo/nueva.dylib"
    chmod u+w "$datos"; cp "$trabajo/nueva.dylib" "$datos"
done

for archivo in "$paquete"/MacOS/*(N) "$paquete"/Frameworks/*.dylib(N) "$paquete"/Frameworks/*.framework/Versions/A/*(N.) "$paquete"/PlugIns/**/*.dylib(N); do
    chmod u+w "$archivo"
    strip -S -x "$archivo" 2>/dev/null || true
done
# Lo aligerado se prueba antes de darlo por bueno: sin los datos de idioma, Qt avisa que no puede ordenar palabras.
if [[ -x "$paquete/MacOS/aula" ]]; then
    codesign --force --deep --sign - "${paquete:h}" 2>/dev/null
    queja="$("$paquete/MacOS/aula" proyectos 2>&1 >/dev/null || true)"
    [[ -z "$queja" ]] || { echo "La copia aligerada no quedó bien: $queja" >&2; exit 1; }
    if [[ -x "$paquete/MacOS/pdftotext" ]] && ! "$paquete/MacOS/pdftotext" -v >/dev/null 2>&1; then
        echo "El lector de PDF no quedó bien." >&2; exit 1
    fi
fi
echo "Paquete: de $antes a $(du -sm "$paquete" | cut -f1) MB"
