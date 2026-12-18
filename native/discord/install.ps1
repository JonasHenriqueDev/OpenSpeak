# Instala o plugin do OpenSpeak no Sunbird (Discord Phoenix) a partir do build local.
#
#   powershell -ExecutionPolicy Bypass -File native/discord/install.ps1
#
# 1. Copia o motor (openspeak-discord.exe + DLLs do Qt/FFmpeg da pasta do OpenSpeak.exe)
#    para %LOCALAPPDATA%\OpenSpeak-Discord.
# 2. Põe a biblioteca nativa em <sunbird>\native\<sha256>.dll, onde o Sunbird procura
#    antes de baixar, e grava esse hash no plugin.
# 3. Copia o plugin para <sunbird>\plugins\openspeak.js.
# Depois, reinicie o Discord pelo atalho do Sunbird e aceite o aviso do código nativo.
param(
    [string]$Build = (Join-Path $PSScriptRoot '..\build\Release'),
    [string]$Dest = (Join-Path $env:LOCALAPPDATA 'OpenSpeak-Discord'),
    [string]$Sunbird = ''
)
$ErrorActionPreference = 'Stop'

$helper = Join-Path $Build 'openspeak-discord.exe'
$dll = Join-Path $Build 'openspeak_sunbird.dll'
$plugin = Join-Path $PSScriptRoot 'plugin\openspeak.js'
foreach ($f in @($helper, $dll, $plugin)) {
    if (-not (Test-Path -LiteralPath $f)) { throw "Não achei $f. Rode native/build.ps1 antes." }
}

if (-not $Sunbird) {
    # A pasta do Sunbird fica nos dados do Phoenix que ele abre (discord.txt do launcher):
    # <canal>\phoenix\sunbird numa instalação do canal (com Update.exe), senão DiscordPhoenix\sunbird.
    $saved = Join-Path $env:LOCALAPPDATA 'Sunbird\discord.txt'
    if (Test-Path -LiteralPath $saved) {
        $app = (Get-Content -LiteralPath $saved -Raw).Trim()
        $Sunbird = if (Test-Path -LiteralPath (Join-Path $app 'Update.exe')) { Join-Path $app 'phoenix\sunbird' }
                   else { Join-Path $env:LOCALAPPDATA 'DiscordPhoenix\sunbird' }
        if (-not (Test-Path -LiteralPath $Sunbird)) { $Sunbird = '' }
    }
}
if (-not $Sunbird) {
    # Sem discord.txt: a primeira pasta do Sunbird já usada.
    $candidates = @('Discord', 'DiscordCanary', 'DiscordPTB', 'DiscordPhoenix') | ForEach-Object {
        Join-Path $env:LOCALAPPDATA "$_\phoenix\sunbird"
        Join-Path $env:LOCALAPPDATA "$_\sunbird"
    }
    $Sunbird = $candidates | Where-Object { Test-Path -LiteralPath (Join-Path $_ 'launcher.conf') } | Select-Object -First 1
    if (-not $Sunbird) { throw "Não achei a pasta do Sunbird. Passe -Sunbird <pasta> (a que tem launcher.conf)." }
}
Write-Host "Sunbird: $Sunbird"

# 1. Motor: o executável e o que ele carrega da pasta do OpenSpeak.exe (sem o app, o
#    servidor, os testes e as bibliotecas de link).
Get-Process openspeak-discord -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$Dest*" } |
    ForEach-Object { Write-Host "Fechando o motor em uso (PID $($_.Id))"; $_ | Stop-Process -Force; $_.WaitForExit(5000) | Out-Null }
New-Item -ItemType Directory -Force -Path $Dest | Out-Null
$skip = @('OpenSpeak.exe', 'openspeak-server.exe', 'tst_*.exe', 'vc_redist*.exe', 'openspeak_sunbird.dll',
          '*.pdb', '*.ilk', '*.exp', '*.lib', '*.manifest')
& robocopy $Build $Dest /E /NFL /NDL /NJH /NJS /NP /XF @skip | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy falhou ($LASTEXITCODE)" }
Write-Host "Motor: $Dest\openspeak-discord.exe"

# 2. Biblioteca nativa pelo hash.
$hash = (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash.ToLowerInvariant()
$native = Join-Path $Sunbird 'native'
New-Item -ItemType Directory -Force -Path $native | Out-Null
$target = Join-Path $native "$hash.dll"
# A mesma DLL já instalada pode estar carregada no Discord (arquivo travado): mantém.
if (-not (Test-Path -LiteralPath $target)) { Copy-Item -LiteralPath $dll -Destination $target }
Write-Host "Biblioteca nativa: $native\$hash.dll"

# 3. Plugin com o hash e, se o motor não está no lugar padrão, o caminho dele.
$text = [IO.File]::ReadAllText($plugin)
$pattern = 'const DLL_SHA256 = "[0-9a-f]{64}";'
if (-not [regex]::IsMatch($text, $pattern)) { throw "Não achei a linha DLL_SHA256 em $plugin." }
$text = [regex]::Replace($text, $pattern, "const DLL_SHA256 = `"$hash`";")
$defaultDest = Join-Path $env:LOCALAPPDATA 'OpenSpeak-Discord'
if ($Dest -ne $defaultDest) {
    $escaped = (Join-Path $Dest 'openspeak-discord.exe').Replace('\', '\\')
    $text = $text.Replace('"%LOCALAPPDATA%\\OpenSpeak-Discord\\openspeak-discord.exe"', "`"$escaped`"")
}
$plugins = Join-Path $Sunbird 'plugins'
New-Item -ItemType Directory -Force -Path $plugins | Out-Null
[IO.File]::WriteAllText((Join-Path $plugins 'openspeak.js'), $text, (New-Object Text.UTF8Encoding $false))
Write-Host "Plugin: $plugins\openspeak.js"

# 4. Cópia de reserva para o vigia (pin\pin-discord.ps1) repor se o Sunbird perder o plugin.
$stash = Join-Path $Dest 'sunbird-plugin'
if (Test-Path -LiteralPath $stash) { Remove-Item -LiteralPath $stash -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stash | Out-Null
Copy-Item -LiteralPath (Join-Path $plugins 'openspeak.js') -Destination $stash
Copy-Item -LiteralPath $dll -Destination (Join-Path $stash "$hash.dll")

Write-Host ''
Write-Host 'Pronto. Reinicie o Discord pelo atalho do Sunbird e aceite o aviso do código nativo do OpenSpeak.'
