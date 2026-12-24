cmake_minimum_required(VERSION 3.21)

project(Aula122 VERSION 0.68.0 LANGUAGES CXX OBJCXX)

# Sin tipo, optimizado (con símbolos para perfilar): lo que se mide en las pruebas tiene que ser lo que usa el autor. Sin esto
# se compilaba sin optimizar y las pantallas parecían tardar el doble (22-dic).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Gui Sql Pdf Test GuiPrivate WidgetsPrivate)

# El núcleo (almacenamiento en .md) va aparte para poder probarlo sin interfaz.
add_library(aula_core STATIC
    src/storage/project_folder.h
    src/storage/project_folder.cpp
    src/storage/cloud.cpp
    src/storage/cloud.h
    src/storage/web.h
    src/storage/web_mac.mm
    src/storage/project_undo.cpp
    src/storage/project_undo.h
    src/storage/action_history.h
    src/storage/marks.h
    src/storage/marks.cpp
    src/document/manuscript.h
    src/document/manuscript.cpp
    src/document/ficha.h
    src/document/ficha.cpp
    src/document/statistics.h
    src/document/statistics.cpp
    src/document/work_time.h
    src/document/work_time.cpp
    src/storage/memory_tidy.h
    src/storage/memory_tidy.cpp
    src/document/spelling.h
    src/document/spelling.cpp
    src/document/punctuation.h
    src/document/punctuation.cpp
    src/document/spelling_system.h
    src/document/spelling_mac.mm
    src/storage/file_watch.h
    src/storage/file_watch.cpp
    src/storage/safe_write.h
    src/storage/safe_write.cpp
    src/storage/open_document.h
    src/storage/open_document.cpp
    src/storage/backups.h
    src/storage/backups.cpp
    src/storage/autosaves.h
    src/storage/autosaves.cpp
    src/storage/app_state.h
    src/storage/app_state.cpp
)
target_include_directories(aula_core PUBLIC src)

# Ortografía: Hunspell (el mismo motor que STARC), enlazado estático para que la app no
# dependa de Homebrew. Los diccionarios van en Contents/Resources/hunspell.
find_path(HUNSPELL_INCLUDE_DIR hunspell/hunspell.hxx PATHS /opt/homebrew/opt/hunspell/include)
find_library(HUNSPELL_LIBRARY NAMES libhunspell-1.7.a hunspell-1.7
             PATHS /opt/homebrew/opt/hunspell/lib NO_DEFAULT_PATH)
target_include_directories(aula_core PRIVATE ${HUNSPELL_INCLUDE_DIR})
target_compile_definitions(aula_core PRIVATE AULA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(aula_core PUBLIC Qt6::Core ${HUNSPELL_LIBRARY} "-framework AppKit")

# Importar de otros programas (STARC, KIT, Final Draft, Word, PDF...).
add_library(aula_import STATIC
    src/import/importer.h
    src/import/importer.cpp
)
target_link_libraries(aula_import PUBLIC aula_core Qt6::Gui Qt6::Sql Qt6::Pdf)

# Toda la interfaz en una biblioteca: la usan la app y las pruebas del editor completo.
add_library(aula_ui STATIC
    src/app/main_window.h
    src/app/main_window.cpp
    src/app/project_flight.cpp
    src/app/hitches.h src/app/fault_report.h
    src/app/fault_report.cpp
    src/app/fault_sender.h
    src/app/fault_sender.cpp
    src/app/updates.h
    src/app/updates.cpp
    src/app/window_drag.h
    src/app/window_drag.cpp
    src/app/window_chrome.h
    src/app/window_chrome_mac.mm
    src/app/settings_dialog.h
    src/app/settings_dialog.cpp
    src/app/settings_history.cpp
    src/app/settings_history.h
    src/app/preferences.h
    src/app/preferences.cpp
    src/theme/app_style.h
    src/theme/theme.h
    src/theme/theme.cpp
    src/theme/flat_button.h
    src/theme/flat_button.cpp
    src/theme/motion.h
    src/theme/motion.cpp
    src/theme/frame_clock.h
    src/theme/frame_clock_mac.mm
    src/theme/spring.h
    src/theme/textures.h
    src/theme/textures.cpp
    src/theme/ink_wear.h
    src/theme/ink_wear.cpp
    src/theme/glass.h
    src/theme/still.cpp
    src/theme/sketches.h
    src/theme/sketches.cpp
    src/theme/glass.cpp
    src/theme/desk.h
    src/theme/desk.cpp
    src/theme/glass_panel.h
    src/theme/glass_panel.cpp
    src/theme/menu_rules.h
    src/theme/menus.h
    src/theme/menus.cpp
    src/theme/parallel.h
    src/theme/parallel.cpp
    src/theme/memory.h
    src/theme/scratch.h
    src/theme/memory.cpp
    src/theme/turns.h
    src/theme/turns.cpp
    src/theme/glass_menu.cpp
    src/theme/glass_field.h
    src/theme/widgets.h
    src/theme/widgets.cpp
    src/theme/flow_layout.h
    src/editor/side_menus.h
    src/editor/side_menus.cpp
    src/editor/memory_page.h
    src/editor/memory_page.cpp
    src/board/board_texture.h
    src/board/board_texture.cpp
    src/board/board_view.h
    src/board/board_view.cpp
    src/projects/recent_projects.h
    src/projects/recent_projects.cpp
    src/projects/mat_paper.h
    src/projects/mat_paper.cpp
    src/projects/paper_shadow.h
    src/projects/paper_shadow.cpp
    src/projects/project_contents.h
    src/projects/project_points.h
    src/projects/project_points.cpp
    src/projects/project_contents.cpp
    src/projects/folder_art.h
    src/projects/folder_art.cpp
    src/projects/folder_cache.cpp
    src/projects/level_gallery.h
    src/projects/level_gallery.cpp
    src/projects/project_folder_item.h
    src/projects/project_folder_item.cpp
    src/projects/quote_note.h
    src/projects/quote_note.cpp
    src/editor/project_page.h
    src/editor/project_page.cpp
    src/editor/ficha_page.h
    src/editor/ficha_page.cpp
    src/editor/statistics_page.h
    src/editor/statistics_page.cpp
    src/editor/film_view.h
    src/editor/film_view.cpp
    src/editor/time_view.h
    src/editor/time_view.cpp
    src/projects/projects_view.h
    src/projects/projects_view.cpp
    src/projects/logo_sticker.h
    src/projects/logo_sticker.cpp
    src/projects/cutting_mat.h
    src/projects/cutting_mat.cpp
   
    src/projects/create_project_dialog.h
    src/projects/create_project_dialog.cpp
    src/editor/page_editor.h
    src/editor/page_editor.cpp
    src/editor/page_format.h
    src/editor/page_format.cpp
    src/editor/page_view.h
    src/editor/page_view.cpp
    src/editor/pane_bar.h
    src/editor/pane_bar.cpp
    src/editor/compare_pane.h
    src/editor/compare_pane.cpp
    src/editor/proofing.h
    src/editor/proofing.cpp
    src/editor/links.h
    src/editor/links.cpp
    src/editor/video_links.h
    src/editor/video_links.cpp
    src/editor/marker.h
    src/editor/marker.cpp
    src/editor/pdf_pages.h
    src/editor/pdf_pages.cpp
    src/editor/exporter.h
    src/editor/exporter.cpp
    src/editor/export_dialog.h
    src/editor/export_dialog.cpp
    src/editor/emphasis.h
    src/editor/emphasis.cpp
    src/editor/suggestions.h
    src/editor/suggestions.cpp
    src/editor/screenplay_layout.h
    src/editor/screenplay_layout.cpp
    src/editor/cork_texture.h
    src/editor/cork_paper.h
    src/editor/cork_paper.cpp
    src/editor/cork_texture.cpp
    src/editor/cork_page.h
    src/editor/cork_items.h
    src/editor/cork_look.h
    src/editor/card_deck.h
    src/editor/cork_page.cpp
    src/editor/carried_card.h
    src/editor/credential.h
    src/editor/credential.cpp
    src/editor/cork_photos.h
    src/editor/cork_photos.cpp
    src/editor/cork_documents.h
    src/editor/cork_documents.cpp
    src/storage/cork_board.h
    src/storage/cork_board.cpp
)
target_link_libraries(aula_ui PUBLIC aula_core aula_import Qt6::Widgets Qt6::GuiPrivate Qt6::WidgetsPrivate
    "-framework QuartzCore")

set(APP_SOURCES src/main.cpp resources/resources.qrc)

set(MACOSX_BUNDLE_ICON_FILE icon.icns)
set(APP_ICON ${CMAKE_CURRENT_SOURCE_DIR}/resources/icon.icns)
set_source_files_properties(${APP_ICON} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
file(GLOB DICTIONARIES ${CMAKE_CURRENT_SOURCE_DIR}/resources/hunspell/*.aff
                       ${CMAKE_CURRENT_SOURCE_DIR}/resources/hunspell/*.dic
                       ${CMAKE_CURRENT_SOURCE_DIR}/resources/hunspell/*.txt)
set_source_files_properties(${DICTIONARIES} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/hunspell")

add_executable(Aula122 MACOSX_BUNDLE ${APP_SOURCES} ${APP_ICON} ${DICTIONARIES})
target_link_libraries(Aula122 PRIVATE aula_ui)
set_target_properties(Aula122 PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "Aula 122"
    MACOSX_BUNDLE_GUI_IDENTIFIER "app.diez50.aula"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in
)

# aula122: la línea de comandos (solo lee). Va dentro del paquete como Contents/MacOS/aula
# (no "aula122": el disco no distingue mayúsculas y chocaría con Aula122) y
# scripts/instalar.sh la enlaza en ~/.local/bin/aula122.
add_executable(aula_cli src/cli/main.cpp src/projects/recent_projects.cpp)
target_link_libraries(aula_cli PRIVATE aula_core)
set_target_properties(aula_cli PROPERTIES OUTPUT_NAME aula)

enable_testing()
add_executable(test_project_folder tests/test_project_folder.cpp)
target_link_libraries(test_project_folder PRIVATE aula_core Qt6::Test)
add_test(NAME project_folder COMMAND test_project_folder)
add_executable(test_manuscript tests/test_manuscript.cpp)
target_link_libraries(test_manuscript PRIVATE aula_core Qt6::Test)
add_test(NAME manuscript COMMAND test_manuscript)
add_executable(test_writer tests/test_writer.cpp
    src/editor/page_view.cpp src/editor/emphasis.cpp src/editor/suggestions.cpp src/editor/screenplay_layout.cpp src/editor/proofing.cpp
    src/editor/links.h src/editor/marker.h src/editor/marker.cpp src/editor/pdf_pages.h src/editor/pdf_pages.cpp
    src/editor/links.cpp src/editor/page_format.cpp src/theme/theme.cpp src/theme/flat_button.cpp
    src/editor/pane_bar.cpp src/editor/compare_pane.cpp src/theme/motion.cpp src/theme/glass_menu.cpp src/theme/widgets.h src/theme/widgets.cpp src/theme/glass.h src/theme/glass.cpp src/theme/parallel.h src/theme/parallel.cpp src/theme/turns.h src/theme/turns.cpp src/theme/memory.h src/theme/memory.cpp src/theme/desk.h src/theme/desk.cpp
    src/projects/projects_view.cpp src/projects/logo_sticker.cpp src/projects/cutting_mat.cpp src/board/board_texture.cpp src/board/board_view.cpp src/theme/textures.cpp src/theme/sketches.cpp src/theme/ink_wear.cpp src/projects/mat_paper.cpp src/projects/paper_shadow.cpp src/storage/cork_board.cpp src/projects/project_contents.cpp src/projects/project_points.cpp src/projects/folder_art.cpp src/projects/folder_cache.cpp src/projects/project_folder_item.cpp src/projects/quote_note.cpp src/editor/cork_paper.cpp src/app/preferences.cpp
    src/projects/recent_projects.cpp resources/resources.qrc)
target_link_libraries(test_writer PRIVATE aula_core Qt6::Pdf Qt6::Widgets Qt6::Test Qt6::GuiPrivate Qt6::WidgetsPrivate)
add_test(NAME writer COMMAND test_writer)
# Sin ventana real: así no depende de qué app esté al frente mientras corre.
set_tests_properties(writer PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
add_executable(test_importer tests/test_importer.cpp)
target_link_libraries(test_importer PRIVATE aula_import Qt6::Test)
add_test(NAME importer COMMAND test_importer)

# El formato de los documentos (estándar de la industria), fijado.
add_executable(test_format tests/test_format.cpp src/editor/page_format.cpp src/editor/page_format.h)
target_link_libraries(test_format PRIVATE aula_core Qt6::Gui Qt6::Test)
target_include_directories(test_format PRIVATE src)
add_test(NAME format COMMAND test_format)
set_tests_properties(format PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
add_executable(test_ficha tests/test_ficha.cpp)
target_link_libraries(test_ficha PRIVATE aula_core Qt6::Test)
add_test(NAME ficha COMMAND test_ficha)
add_executable(test_ficha_page tests/test_ficha_page.cpp)
target_link_libraries(test_ficha_page PRIVATE aula_ui Qt6::Test)
add_test(NAME ficha_page COMMAND test_ficha_page)
set_tests_properties(ficha_page PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Ortografía y puntuación.
add_executable(test_spelling tests/test_spelling.cpp)
target_link_libraries(test_spelling PRIVATE aula_core Qt6::Test)
add_test(NAME spelling COMMAND test_spelling)

add_executable(test_cli tests/test_cli.cpp)
target_link_libraries(test_cli PRIVATE aula_core Qt6::Test)
target_compile_definitions(test_cli PRIVATE AULA_CLI="$<TARGET_FILE:aula_cli>")
add_dependencies(test_cli aula_cli)
add_test(NAME cli COMMAND test_cli)

# El editor completo: guardado, conflictos, cierre, ⌘Z y ⇧⌘Z sobre proyectos temporales.
add_executable(test_editor tests/test_editor.cpp resources/resources.qrc)
target_link_libraries(test_editor PRIVATE aula_ui Qt6::Test)
add_test(NAME editor COMMAND test_editor)
add_executable(test_exporter tests/test_exporter.cpp)
target_link_libraries(test_exporter PRIVATE aula_ui Qt6::Test)
add_test(NAME exporter COMMAND test_exporter)
set_tests_properties(editor exporter PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Los PDF del proyecto y el marcatextos.
add_executable(test_pdf tests/test_pdf.cpp resources/resources.qrc)
target_link_libraries(test_pdf PRIVATE aula_ui Qt6::Test)
add_test(NAME pdf COMMAND test_pdf)
set_tests_properties(pdf PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# El corcho: guardar, reabrir, conflictos, ⌘Z y pintar en cualquier zoom.
add_executable(test_cork tests/test_cork.cpp resources/resources.qrc)
target_link_libraries(test_cork PRIVATE aula_ui Qt6::Test)
add_test(NAME cork COMMAND test_cork)
set_tests_properties(cork PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Qué tan rápido se leen, se hacen y se pintan las texturas (con AULA_TEXTURAS=<carpeta>, las de verdad).
add_executable(test_textures tests/test_textures.cpp resources/resources.qrc)
target_link_libraries(test_textures PRIVATE aula_ui Qt6::Test)
add_test(NAME textures COMMAND test_textures)
set_tests_properties(textures PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# La app entera, filmada cuadro por cuadro: 60 cuadros por segundo, sin destellos ni saltos.
add_executable(test_fluidity tests/test_fluidity.cpp tests/film.h resources/resources.qrc)
target_link_libraries(test_fluidity PRIVATE aula_ui Qt6::Test)
add_test(NAME fluidity COMMAND test_fluidity)
# Mide tiempos: sola, sin otras pruebas al lado.
set_tests_properties(fluidity PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=2" RUN_SERIAL TRUE)
