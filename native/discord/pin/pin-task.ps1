# Registra (ou remove) a tarefa agendada que mantém o Discord na versão do Sunbird.
#
#   powershell -ExecutionPolicy Bypass -File pin-task.ps1          # instala e registra
#   powershell -ExecutionPolicy Bypass -File pin-task.ps1 -Remove  # desfaz a tarefa
#
# Copia pin-discord.ps1 e run-hidden.vbs para %LOCALAPPDATA%\OpenSpeak-Discord e cria a
# tarefa "OpenSpeak - Discord na versão do Sunbird": no logon e a cada 2 horas, como o
# usuário atual, sem janela. -Remove só apaga a tarefa e os dois scripts; o Discord
# instalado, a versão anterior guardada e o registro (pin-discord.log) ficam.
param(
    [switch]$Remove,
    [string]$Dest = (Join-Path $env:LOCALAPPDATA 'OpenSpeak-Discord')
)
$ErrorActionPreference = 'Stop'
$name = 'OpenSpeak - Discord na versão do Sunbird'

if ($Remove) {
    if (Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue) {
        Unregister-ScheduledTask -TaskName $name -Confirm:$false
        Write-Host "Tarefa removida: $name"
    } else {
        Write-Host 'A tarefa não estava registrada.'
    }
    foreach ($f in 'pin-discord.ps1', 'run-hidden.vbs') {
        Remove-Item -LiteralPath (Join-Path $Dest $f) -ErrorAction SilentlyContinue
    }
    Write-Host 'Para o Discord voltar a se atualizar sozinho: rode o instalador do Sunbird com'
    Write-Host '--discord <pasta do Discord do canal> e recoloque o Discord na inicialização pelo próprio Discord.'
    return
}

New-Item -ItemType Directory -Force -Path $Dest | Out-Null
foreach ($f in 'pin-discord.ps1', 'run-hidden.vbs') {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $f) -Destination (Join-Path $Dest $f) -Force
}
$vbs = Join-Path $Dest 'run-hidden.vbs'
$action = New-ScheduledTaskAction -Execute "$env:SystemRoot\System32\wscript.exe" -Argument "`"$vbs`""
$user = [Security.Principal.WindowsIdentity]::GetCurrent().Name
$atLogon = New-ScheduledTaskTrigger -AtLogOn -User $user
$every2h = New-ScheduledTaskTrigger -Once -At (Get-Date).AddMinutes(5) -RepetitionInterval (New-TimeSpan -Hours 2) -RepetitionDuration (New-TimeSpan -Days 3650)
$settings = New-ScheduledTaskSettingsSet -StartWhenAvailable -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -ExecutionTimeLimit (New-TimeSpan -Minutes 30) -MultipleInstances IgnoreNew
$principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
Register-ScheduledTask -TaskName $name -Action $action -Trigger @($atLogon, $every2h) -Settings $settings `
    -Principal $principal -Description 'Mantém o Discord Phoenix na versão que o Sunbird remenda e o plugin do OpenSpeak instalado (native/discord/pin).' -Force | Out-Null
Write-Host "Tarefa registrada: $name (no logon e a cada 2 horas)"
Write-Host "Registro: $Dest\pin-discord.log"
