# Instala a sincronizacao automatica: cria a tarefa agendada (a cada 5
# minutos e ao entrar no Windows) e roda a primeira sincronizacao agora.
$ErrorActionPreference = 'Stop'
$ScriptDir = $PSScriptRoot
$SyncScript = Join-Path $ScriptDir 'sync.ps1'
$ConfigFile = Join-Path $ScriptDir 'config.json'

Write-Host ''
Write-Host 'PS5 Trophy Sync - instalacao'
Write-Host '----------------------------'
Write-Host 'Ele baixa os backups de trofeus do PS5 para Documentos\TrophyBackups'
Write-Host 'e mantem essa pasta sincronizada com Google Drive e OneDrive.'
Write-Host ''

$detected = & $SyncScript -DetectOnly
$source = ''; $google = ''; $onedrive = ''
foreach ($line in $detected) {
    if ($line -like 'SOURCE=*') { $source = $line.Substring(7) }
    if ($line -like 'GOOGLE=*') { $google = $line.Substring(7) }
    if ($line -like 'ONEDRIVE=*') { $onedrive = $line.Substring(9) }
}
Write-Host "Pasta de backups do PC : $source"
if ($google) { Write-Host "Google Drive           : $google" }
else { Write-Host 'Google Drive           : NAO encontrado (instale/entre no Google Drive para computador)' }
if ($onedrive) { Write-Host "OneDrive               : $onedrive" }
else { Write-Host 'OneDrive               : NAO encontrado (entre no OneDrive)' }
Write-Host ''

$oldIp = ''
if (Test-Path $ConfigFile) {
    try { $oldIp = [string](Get-Content $ConfigFile -Raw -Encoding UTF8 | ConvertFrom-Json).ps5Ip } catch { }
}
$hint = if ($oldIp) { " [$oldIp]" } else { ' (Enter para pular e sincronizar so a pasta do PC)' }
$ip = Read-Host "IP do PS5 na rede$hint"
if (-not $ip) { $ip = $oldIp }
if ($ip -and $ip -notmatch '^\d{1,3}(\.\d{1,3}){3}$') {
    Write-Host "IP invalido: $ip . Rode o INSTALAR.bat de novo."
    return
}

$config = [ordered]@{
    ps5Ip = $ip
    ps5Port = 2727
    cloudFolder = 'PS5-Trophy-Backups'
    sourceDir = ''
    googleDriveRoot = ''
    oneDriveRoot = ''
}
# preserva ajustes manuais ja feitos no config.json
if (Test-Path $ConfigFile) {
    try {
        $old = Get-Content $ConfigFile -Raw -Encoding UTF8 | ConvertFrom-Json
        foreach ($k in 'ps5Port', 'cloudFolder', 'sourceDir', 'googleDriveRoot', 'oneDriveRoot') {
            if ($old.PSObject.Properties.Name -contains $k -and "$($old.$k)" -ne '') { $config[$k] = $old.$k }
        }
    } catch { }
}
[IO.File]::WriteAllText($ConfigFile, ($config | ConvertTo-Json), (New-Object Text.UTF8Encoding($false)))
Write-Host "Configuracao salva em $ConfigFile"

$powershell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
$action = New-ScheduledTaskAction -Execute $powershell `
    -Argument ('-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "{0}"' -f $SyncScript)
$logon = New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME
$daily = New-ScheduledTaskTrigger -Daily -At '00:00'
$rep = New-ScheduledTaskTrigger -Once -At '00:00' `
    -RepetitionInterval (New-TimeSpan -Minutes 5) `
    -RepetitionDuration (New-TimeSpan -Hours 23 -Minutes 55)
$daily.Repetition = $rep.Repetition
$settings = New-ScheduledTaskSettingsSet -StartWhenAvailable -MultipleInstances IgnoreNew `
    -ExecutionTimeLimit (New-TimeSpan -Minutes 30) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
$principal = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive
Register-ScheduledTask -TaskName 'PS5 Trophy Sync' -Action $action -Trigger @($logon, $daily) `
    -Settings $settings -Principal $principal -Force | Out-Null
Write-Host 'Tarefa agendada criada: "PS5 Trophy Sync" (a cada 5 minutos e ao entrar no Windows).'
Write-Host ''
Write-Host 'Rodando a primeira sincronizacao agora...'
Write-Host ''
& $SyncScript
Write-Host ''
Write-Host 'Instalado. Nao mova nem apague esta pasta; se mover, rode o INSTALAR.bat de novo.'
if (-not $google -or -not $onedrive) {
    Write-Host 'Quando o Google Drive/OneDrive estiver instalado e logado, a sincronizacao passa a inclui-lo sozinha.'
}
