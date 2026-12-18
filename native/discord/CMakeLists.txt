# Plugin do Sunbird (Discord Phoenix): o motor do OpenSpeak num processo auxiliar
# (openspeak-discord.exe) e a DLL que o plugin carrega no Discord para abri-lo.
# O plugin em si é discord/plugin/openspeak.js; a instalação, discord/install.ps1.

# Motor + player. Sai na pasta do OpenSpeak.exe e usa as DLLs do Qt que o windeployqt copia lá.
qt_add_executable(openspeak-discord WIN32
    helper/main.cpp
    helper/DiscordBridge.cpp helper/DiscordBridge.h
    helper/PlayerController.cpp helper/PlayerController.h
    helper/PanelController.cpp helper/PanelController.h
)
qt_add_resources(openspeak-discord discord_player PREFIX "/" BASE helper FILES helper/Player.qml helper/Panel.qml)
# Mesmo controle de volume do app (trava em 100%, passa disso até 500%), ao lado do Player.qml.
qt_add_resources(openspeak-discord discord_volume PREFIX "/" BASE ../client/qml
    FILES ../client/qml/VolumeSlider.qml ../client/qml/AppSlider.qml)
target_include_directories(openspeak-discord PRIVATE helper)
target_link_libraries(openspeak-discord PRIVATE openspeak_engine Qt6::Quick user32)

# DLL carregada dentro do Discord: só Win32 e o CRT estático, sem Qt.
add_library(openspeak_sunbird SHARED sunbird/OpenSpeakSunbird.cpp)
set_target_properties(openspeak_sunbird PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_compile_definitions(openspeak_sunbird PRIVATE UNICODE _UNICODE)
