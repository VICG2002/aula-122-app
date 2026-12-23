# Aula 122

Software de escritura en español para guion, novela, ensayo y poesía. Todo lo que escribes son archivos `.md` en una
carpeta tuya: se abren con cualquier editor y no dependen de esta app.

- Guion con el formato de la industria, paginación, diálogo dual, números de escena y Fountain por dentro.
- Versiones de cada documento, comparación lado a lado y copias de seguridad automáticas.
- Corcho con post-its, fichas, fotos, hilos y páginas de tus documentos.
- Fichas de personajes y locaciones, estadísticas de la película y tiempo de trabajo.
- Ortografía y puntuación en español, sin inteligencia artificial.
- Importa Final Draft, Fountain, Word, PDF, STARC y KIT Scenarist. Exporta PDF, Word, Fountain y Markdown.

Es local: solo sale a internet para traer la miniatura de un video que pegues en el corcho y para revisar, una vez al
día, si hay una versión nueva. Lo segundo se apaga en Ajustes › General.

## Instalar

Descarga el instalador en [Releases](../../releases/latest). Pide una Mac con chip de Apple y macOS 27 o más nuevo.

La app no está certificada por Apple, así que la primera vez macOS la bloquea. Ábrela una vez, elige «Listo» y después ve a
Ajustes del Sistema › Privacidad y seguridad › «Abrir de todos modos».

## Compilar

```bash
brew install cmake qt hunspell poppler
cmake -B build -DCMAKE_PREFIX_PATH="$(brew --prefix)" && cmake --build build -j 8
(cd build && ctest)
open build/Aula122.app
```

`scripts/instalador-mac.sh` arma el `.dmg`.

## Este repositorio

Es una copia del código de cada versión publicada, sin la historia de desarrollo.

## Licencia y créditos

GPLv3 (ver `LICENSE`). Aula 122 la hace Diez50 y deriva de [Story Architect (STARC)](https://github.com/story-apps/starc), de Story Apps.

- Qt 6 (LGPLv3), Hunspell (LGPL/GPL/MPL) y poppler (GPL).
- Diccionario es-MX del proyecto RLA-ES, el que usa LibreOffice (GPLv3, LGPLv3 o MPL 1.1).
- Iconos: Material Design Icons, de Pictogrammers.
