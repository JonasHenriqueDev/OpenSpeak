# Mantém o Discord Phoenix na versão que o Sunbird remenda, com o plugin do OpenSpeak.
#
# Roda sozinho pelo Agendador de Tarefas (veja pin-task.ps1) e não precisa de nada aberto.
# A cada execução:
#  1. Tira a entrada "Discord" da inicialização do Windows, que abre a instalação do
#     canal (%LOCALAPPDATA%\Discord), atualizada pelo Discord por conta própria.
#  2. Faz o Sunbird abrir %LOCALAPPDATA%\DiscordPhoenix\app (o discord.txt dele).
#  3. Repõe o plugin e a biblioteca nativa do OpenSpeak se sumirem do Sunbird.
#  4. Lê o discord.json do Sunbird. Se ele indicar outra versão do Discord, baixa o
#     pacote do servidor do Discord, confere tamanho, SHA-256, assinatura e versão, e
#     troca a instalação só com o Discord fechado (a anterior fica em app.previous-<versão>).
#
#   powershell -ExecutionPolicy Bypass -File pin-discord.ps1 [-DryRun]
#
# -DryRun mostra o que faria sem mudar nada. Registro em pin-discord.log ao lado.
param(
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$local = $env:LOCALAPPDATA
$base = $PSScriptRoot
$logFile = Join-Path $base 'pin-discord.log'
$phoenix = Join-Path $local 'DiscordPhoenix'
$app = Join-Path $phoenix 'app'
$launcherHome = Join-Path $local 'Sunbird'
$dataHome = Join-Path $phoenix 'sunbird'
$stash = Join-Path $base 'sunbird-plugin'
$manifestUrl = 'https://assets.sunbird.tools/discord.json'
$platform = 'windows-x86_64'
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'

function Write-Log([string]$text) {
    $line = '{0:yyyy-MM-dd HH:mm:ss} {1}{2}' -f (Get-Date), $(if ($DryRun) { '[simulação] ' } else { '' }), $text
    Write-Host $line
    if (-not $DryRun) {
        if ((Test-Path -LiteralPath $logFile) -and (Get-Item -LiteralPath $logFile).Length -gt 1MB) {
            Move-Item -LiteralPath $logFile -Destination "$logFile.old" -Force
        }
        Add-Content -LiteralPath $logFile -Value $line -Encoding UTF8
    }
}

function Get-FileVersion([string]$exe) {
    if (-not (Test-Path -LiteralPath $exe)) { return $null }
    $v = (Get-Item -LiteralPath $exe).VersionInfo.ProductVersion
    if ($v) { return $v.Trim() }
    return $null
}

function Test-DiscordRunning {
    # Qualquer processo desta instalação, ou o launcher do Sunbird começando a abrir uma.
    $running = Get-Process -ErrorAction SilentlyContinue | Where-Object {
        try { $_.Path -and ($_.Path.StartsWith("$phoenix\", [StringComparison]::OrdinalIgnoreCase)) } catch { $false }
    }
    $launcher = Get-Process -Name sunbird -ErrorAction SilentlyContinue
    return [bool]($running -or $launcher)
}

function Assert-DiscordBuild([string]$dir, [string]$version) {
    # O pacote tem que ser um Discord Phoenix assinado pela Discord Inc. e na versão pedida.
    $exe = Join-Path $dir 'Discord.exe'
    if (-not (Test-Path -LiteralPath (Join-Path $dir 'discord_media.exe'))) { throw "o pacote não tem discord_media.exe" }
    $sig = Get-AuthenticodeSignature -LiteralPath $exe
    if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch '(^|, )O=Discord Inc\.(,|$)') {
        throw "assinatura do Discord.exe inválida ($($sig.Status), $($sig.SignerCertificate.Subject))"
    }
    $got = Get-FileVersion $exe
    if ($got -ne $version) { throw "o Discord.exe do pacote é a versão $got, não $version" }
}

function Expand-Brotli([string]$source, [string]$target) {
    # O PowerShell 5.1 (.NET Framework) não lê brotli: usa o Node ou o brotli.exe do Git.
    $node = Get-Command node -ErrorAction SilentlyContinue
    if ($node) {
        $js = "const z=require('zlib'),f=require('fs');require('stream').pipeline(f.createReadStream(process.argv[1]),z.createBrotliDecompress(),f.createWriteStream(process.argv[2]),e=>{if(e){console.error(e.message);process.exit(1)}})"
        & $node.Source -e $js $source $target
        if ($LASTEXITCODE -ne 0) { throw "o Node não descompactou o pacote" }
        return
    }
    $brotli = @((Get-Command brotli -ErrorAction SilentlyContinue).Source,
                "$env:ProgramFiles\Git\mingw64\bin\brotli.exe") | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
    if (-not $brotli) { throw "falta o Node ou o brotli.exe para abrir o pacote do Discord" }
    & $brotli -d -f -o $target $source
    if ($LASTEXITCODE -ne 0) { throw "o brotli não descompactou o pacote" }
}

function Invoke-Pin {
    # 1. Inicialização do Windows: a instalação do canal se atualiza sozinha.
    $run = Get-ItemProperty -Path $runKey -ErrorAction SilentlyContinue
    if ($run -and $run.Discord -and $run.Discord -match '\\Discord\\Update\.exe') {
        Write-Log "removendo a entrada 'Discord' da inicialização: $($run.Discord)"
        if (-not $DryRun) { Remove-ItemProperty -Path $runKey -Name 'Discord' }
    }

    # 2. O Sunbird abre a instalação fixa.
    $pinnedInstalled = Test-Path -LiteralPath (Join-Path $app 'Discord.exe')
    $discordTxt = Join-Path $launcherHome 'discord.txt'
    if ($pinnedInstalled -and (Test-Path -LiteralPath $launcherHome)) {
        $saved = if (Test-Path -LiteralPath $discordTxt) { (Get-Content -LiteralPath $discordTxt -Raw).Trim() } else { '' }
        if ($saved -ne $app) {
            Write-Log "o Sunbird apontava para '$saved'; voltando para $app"
            if (-not $DryRun) { [IO.File]::WriteAllText($discordTxt, $app, (New-Object Text.UTF8Encoding $false)) }
        }
    }

    # 3. Plugin do OpenSpeak (cópia guardada pelo install.ps1).
    $stashPlugin = Join-Path $stash 'openspeak.js'
    $stashDll = Get-ChildItem -LiteralPath $stash -Filter '*.dll' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ((Test-Path -LiteralPath $stashPlugin) -and $stashDll -and (Test-Path -LiteralPath $dataHome)) {
        $plugin = Join-Path $dataHome 'plugins\openspeak.js'
        $dll = Join-Path $dataHome "native\$($stashDll.Name)"
        $same = (Test-Path -LiteralPath $plugin) -and
                ((Get-FileHash -LiteralPath $plugin).Hash -eq (Get-FileHash -LiteralPath $stashPlugin).Hash)
        if (-not $same) {
            Write-Log "repondo o plugin do OpenSpeak em $plugin"
            if (-not $DryRun) {
                New-Item -ItemType Directory -Force -Path (Split-Path $plugin) | Out-Null
                Copy-Item -LiteralPath $stashPlugin -Destination $plugin -Force
            }
        }
        if (-not (Test-Path -LiteralPath $dll)) {
            Write-Log "repondo a biblioteca nativa do OpenSpeak em $dll"
            if (-not $DryRun) {
                New-Item -ItemType Directory -Force -Path (Split-Path $dll) | Out-Null
                Copy-Item -LiteralPath $stashDll.FullName -Destination $dll
            }
        }
    }

    # 4. Versão indicada pelo Sunbird.
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    try {
        $manifest = Invoke-RestMethod -Uri $manifestUrl -UseBasicParsing -TimeoutSec 30
    } catch {
        Write-Log "sem acesso ao discord.json do Sunbird ($($_.Exception.Message)); nada muda"
        return
    }
    $pin = $manifest.distros.$platform
    if (-not $pin -or $pin.version -notmatch '^\d+(\.\d+){1,3}$' -or $pin.sha256 -notmatch '^[0-9a-f]{64}$' -or
        $pin.url -notmatch '^https://[a-z0-9.-]+\.dl2\.discordapp\.net/distro/phoenix/[A-Za-z0-9./_-]+$' -or
        -not ($pin.size -as [long]) -or [long]$pin.size -le 0 -or [long]$pin.size -gt 1GB) {
        Write-Log "discord.json do Sunbird sem uma versão válida para $platform; nada muda"
        return
    }
    $version = [string]$pin.version
    $installed = Get-FileVersion (Join-Path $app 'Discord.exe')
    if ($installed -eq $version) {
        Write-Host "Discord $installed é a versão do Sunbird; nada a fazer."
        return
    }
    Write-Log "o Sunbird indica o Discord $version; instalado: $(if ($installed) { $installed } else { 'nenhum' })"
    if ($DryRun) { return }

    # Preparado ao lado (mesmo disco, para a troca ser só renomear).
    $staged = Join-Path $phoenix "app.pin-$version"
    $ready = Join-Path $staged '.verificado'
    if (-not (Test-Path -LiteralPath $ready)) {
        $work = Join-Path $base 'download'
        if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
        if (Test-Path -LiteralPath $staged) { Remove-Item -LiteralPath $staged -Recurse -Force }
        New-Item -ItemType Directory -Force -Path $work | Out-Null
        try {
            $distro = Join-Path $work 'full.distro'
            Write-Log "baixando $($pin.url)"
            & "$env:SystemRoot\System32\curl.exe" -fsSL --retry 4 --max-filesize 1073741824 -o $distro $pin.url
            if ($LASTEXITCODE -ne 0) { throw "o download falhou (curl $LASTEXITCODE)" }
            $size = (Get-Item -LiteralPath $distro).Length
            if ($size -ne [long]$pin.size) { throw "tamanho $size, esperado $($pin.size)" }
            $sha = (Get-FileHash -LiteralPath $distro -Algorithm SHA256).Hash.ToLowerInvariant()
            if ($sha -ne $pin.sha256) { throw "SHA-256 $sha, esperado $($pin.sha256)" }

            $tar = Join-Path $work 'full.tar'
            Expand-Brotli $distro $tar
            Remove-Item -LiteralPath $distro
            $unpacked = Join-Path $work 'x'
            New-Item -ItemType Directory -Force -Path $unpacked | Out-Null
            # O tar do Windows recusa caminhos absolutos e com "..".
            & "$env:SystemRoot\System32\tar.exe" -xf $tar -C $unpacked files
            if ($LASTEXITCODE -ne 0) { throw "o tar não extraiu o pacote ($LASTEXITCODE)" }
            Assert-DiscordBuild (Join-Path $unpacked 'files') $version
            Move-Item -LiteralPath (Join-Path $unpacked 'files') -Destination $staged
            Set-Content -LiteralPath $ready -Value $pin.sha256
            Write-Log "Discord $version pronto em $staged"
        } finally {
            Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
        }
    }

    if (Test-DiscordRunning) {
        Write-Log "Discord aberto: a troca para $version fica para quando ele estiver fechado"
        return
    }
    # Guarda só a versão anterior mais recente (as outras o Discord ainda serve para baixar).
    Get-ChildItem -LiteralPath $phoenix -Directory -Filter 'app.previous-*' | Remove-Item -Recurse -Force
    $previous = Join-Path $phoenix "app.previous-$(if ($installed) { $installed } else { 'desconhecida' })"
    if (Test-Path -LiteralPath $app) { Rename-Item -LiteralPath $app -NewName (Split-Path $previous -Leaf) }
    try {
        Remove-Item -LiteralPath $ready
        Rename-Item -LiteralPath $staged -NewName 'app'
    } catch {
        if ((-not (Test-Path -LiteralPath $app)) -and (Test-Path -LiteralPath $previous)) {
            Rename-Item -LiteralPath $previous -NewName 'app'
        }
        throw
    }
    Write-Log "Discord trocado: $installed -> $version (anterior em $previous)"
}

# Uma execução por vez.
$mutex = New-Object Threading.Mutex($false, 'Local\OpenSpeakDiscordPin')
if (-not $mutex.WaitOne(0)) { Write-Host 'Outra execução em andamento.'; exit 0 }
$code = 0
try {
    Invoke-Pin
} catch {
    Write-Log "erro: $($_.Exception.Message)"
    $code = 1
} finally {
    $mutex.ReleaseMutex()
    $mutex.Dispose()
}
exit $code
