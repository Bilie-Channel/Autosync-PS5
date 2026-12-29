# PS5 Trophy Sync
# Baixa os backups de trofeus que estao no PS5 (painel web do PS5 Trophy
# Manager) para Documentos\TrophyBackups e mantem essa pasta sincronizada
# com o Google Drive e o OneDrive instalados neste PC.
#
# Regras de seguranca:
#  - nunca apaga backup de lugar nenhum;
#  - se o mesmo arquivo existir com conteudo diferente, a versao mais nova
#    vence e a antiga vai para a subpasta Conflitos (nada se perde);
#  - o backup "original" nunca e sobrescrito.
param([switch]$DetectOnly)

$ErrorActionPreference = 'Stop'
# O painel do PS5 e rede local: nunca passar por proxy do Windows.
try { [System.Net.WebRequest]::DefaultWebProxy = $null } catch { }
$ScriptDir = $PSScriptRoot
if (-not $ScriptDir) { $ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path }
$LogDir = Join-Path $ScriptDir 'logs'
$LogFile = Join-Path $LogDir 'sync.log'
$ConfigFile = Join-Path $ScriptDir 'config.json'
$StateFile = Join-Path $ScriptDir 'state.json'

function Write-Log([string]$Msg) {
    $line = '{0}  {1}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $Msg
    Write-Host $line
    try {
        if (-not (Test-Path $LogDir)) { New-Item -ItemType Directory -Path $LogDir -Force | Out-Null }
        if ((Test-Path $LogFile) -and (Get-Item $LogFile).Length -gt 1000000) {
            Move-Item $LogFile ($LogFile + '.old') -Force
        }
        Add-Content -Path $LogFile -Value $line -Encoding UTF8
    } catch { }
}

function Get-Config {
    $cfg = @{
        ps5Ip          = ''
        ps5Port        = 2727
        cloudFolder    = 'PS5-Trophy-Backups'
        sourceDir      = ''
        googleDriveRoot = ''
        oneDriveRoot   = ''
    }
    if (Test-Path $ConfigFile) {
        try {
            $json = Get-Content $ConfigFile -Raw -Encoding UTF8 | ConvertFrom-Json
            foreach ($k in @($cfg.Keys)) {
                if ($json.PSObject.Properties.Name -contains $k -and $null -ne $json.$k -and "$($json.$k)" -ne '') {
                    $cfg[$k] = $json.$k
                }
            }
        } catch {
            Write-Log "config.json ilegivel, usando padroes: $($_.Exception.Message)"
        }
    }
    return $cfg
}

function Find-OneDriveRoot {
    foreach ($envName in 'OneDriveConsumer', 'OneDrive', 'OneDriveCommercial') {
        $v = [Environment]::GetEnvironmentVariable($envName)
        if ($v -and (Test-Path $v)) { return $v }
    }
    try {
        $reg = Get-ItemProperty 'HKCU:\Software\Microsoft\OneDrive\Accounts\Personal' -ErrorAction Stop
        if ($reg.UserFolder -and (Test-Path $reg.UserFolder)) { return $reg.UserFolder }
    } catch { }
    $guess = Join-Path $env:USERPROFILE 'OneDrive'
    if ($env:USERPROFILE -and (Test-Path $guess)) { return $guess }
    return ''
}

function Find-GoogleDriveRoot {
    $candidates = New-Object System.Collections.Generic.List[string]
    try {
        foreach ($drive in (Get-PSDrive -PSProvider FileSystem -ErrorAction Stop)) {
            foreach ($name in 'Meu Drive', 'My Drive') {
                $candidates.Add((Join-Path $drive.Root $name))
            }
        }
    } catch { }
    if ($env:USERPROFILE) {
        foreach ($name in 'Meu Drive', 'My Drive', 'Google Drive\Meu Drive', 'Google Drive\My Drive', 'Google Drive') {
            $candidates.Add((Join-Path $env:USERPROFILE $name))
        }
        try {
            foreach ($dir in (Get-ChildItem $env:USERPROFILE -Directory -Filter 'Google Drive*' -ErrorAction Stop)) {
                foreach ($name in 'Meu Drive', 'My Drive') { $candidates.Add((Join-Path $dir.FullName $name)) }
                $candidates.Add($dir.FullName)
            }
        } catch { }
    }
    foreach ($c in $candidates) {
        if (Test-Path $c) { return $c }
    }
    return ''
}

function Get-SourceDir($cfg) {
    if ($cfg.sourceDir) { return [string]$cfg.sourceDir }
    $docs = [Environment]::GetFolderPath('MyDocuments')
    if (-not $docs) { $docs = Join-Path $env:USERPROFILE 'Documents' }
    return (Join-Path $docs 'TrophyBackups')
}

function Copy-Preserve([string]$Src, [string]$Dst) {
    $tmp = $Dst + '.part'
    Copy-Item $Src $tmp -Force
    Move-Item $tmp $Dst -Force
    (Get-Item $Dst).LastWriteTimeUtc = (Get-Item $Src).LastWriteTimeUtc
}

function Get-Hash([string]$Path) {
    return (Get-FileHash $Path -Algorithm SHA256).Hash
}

# Une as pastas: todo .zip que existe em qualquer uma passa a existir em
# todas, sempre com a versao mais nova. Nunca apaga.
function Sync-Folders([string[]]$Folders) {
    $copied = 0; $conflicts = 0
    $names = @{}
    foreach ($folder in $Folders) {
        if (-not (Test-Path $folder)) { New-Item -ItemType Directory -Path $folder -Force | Out-Null }
        foreach ($f in (Get-ChildItem $folder -Filter '*.zip' -File -ErrorAction SilentlyContinue)) {
            if (-not $names.ContainsKey($f.Name.ToLowerInvariant())) { $names[$f.Name.ToLowerInvariant()] = $f.Name }
        }
    }
    foreach ($name in $names.Values) {
        $candidates = @()
        for ($i = 0; $i -lt $Folders.Count; $i++) {
            $p = Join-Path $Folders[$i] $name
            if (Test-Path $p) {
                $item = Get-Item $p
                $candidates += [pscustomobject]@{ Path = $p; Folder = $Folders[$i]; Priority = $i; Time = $item.LastWriteTimeUtc; Length = $item.Length }
            }
        }
        if ($candidates.Count -eq 0) { continue }
        $winner = $candidates | Sort-Object @{ Expression = 'Time'; Descending = $true }, @{ Expression = 'Priority'; Descending = $false } | Select-Object -First 1
        $winnerHash = $null
        foreach ($folder in $Folders) {
            $dst = Join-Path $folder $name
            if ($dst -eq $winner.Path) { continue }
            if (Test-Path $dst) {
                $item = Get-Item $dst
                if ($item.Length -eq $winner.Length -and $item.LastWriteTimeUtc -eq $winner.Time) { continue }
                if (-not $winnerHash) { $winnerHash = Get-Hash $winner.Path }
                if ((Get-Hash $dst) -eq $winnerHash) { continue }
                # conteudo diferente: guarda a versao que vai perder
                $confDir = Join-Path $folder 'Conflitos'
                if (-not (Test-Path $confDir)) { New-Item -ItemType Directory -Path $confDir -Force | Out-Null }
                $base = [IO.Path]::GetFileNameWithoutExtension($name)
                $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
                $keep = Join-Path $confDir ("{0}.conflito-{1}.zip" -f $base, $stamp)
                $n = 1
                while (Test-Path $keep) { $n++; $keep = Join-Path $confDir ("{0}.conflito-{1}-{2}.zip" -f $base, $stamp, $n) }
                Copy-Preserve $dst $keep
                $conflicts++
                Write-Log "Conflito em $name : versao antiga guardada em $keep"
            }
            Copy-Preserve $winner.Path $dst
            $copied++
            Write-Log "Sincronizado: $name -> $folder"
        }
    }
    return @{ Copied = $copied; Conflicts = $conflicts }
}

function Get-State {
    $state = @{}
    if (Test-Path $StateFile) {
        try {
            $json = Get-Content $StateFile -Raw -Encoding UTF8 | ConvertFrom-Json
            foreach ($prop in $json.PSObject.Properties) { $state[$prop.Name] = [string]$prop.Value }
        } catch { }
    }
    return $state
}

function Save-State($state) {
    $json = $state | ConvertTo-Json
    [IO.File]::WriteAllText($StateFile, $json, (New-Object Text.UTF8Encoding($false)))
}

function Invoke-Panel([string]$Url, [int]$TimeoutSec) {
    # O painel so aceita POST com o cabecalho X-TM; GET devolve a pagina HTML.
    return Invoke-WebRequest -Uri $Url -Method Post -Headers @{ 'X-TM' = '1' } -Body '' -UseBasicParsing -TimeoutSec $TimeoutSec
}

# Acha o painel web do payload (porta 2727, ou a proxima livre).
function Find-Panel([string]$Ip, [int]$FirstPort) {
    for ($port = $FirstPort; $port -lt ($FirstPort + 11); $port++) {
        try {
            $resp = Invoke-Panel ("http://{0}:{1}/allbackups" -f $Ip, $port) 2
            if ($resp.StatusCode -eq 200) {
                $valid = @(([string]$resp.Content -split "`n") | Where-Object { $_ -match '^NPWR[0-9A-Z]{5}_[0-9]{2}\|[0-9a-fA-F]{8}\|' })
                if ($valid.Count -gt 0 -or [string]::IsNullOrWhiteSpace([string]$resp.Content)) {
                    return @{ Base = ("http://{0}:{1}" -f $Ip, $port); List = ($valid -join "`n") }
                }
                Write-Log "Porta $port respondeu, mas nao e a lista de backups (payload antigo?). Tentando a proxima."
            }
        } catch { }
    }
    return $null
}

function Get-StateFiles([string]$Npwr, [bool]$Ps4) {
    if ($Ps4) {
        return @("trophy/data/$Npwr/trophy.img", "trophy/data/$Npwr/sealedkey")
    }
    return @(
        "np_uds/nobackup/stats/$Npwr/stats.dat",
        "np_uds/nobackup/data/$Npwr/events.dat",
        "np_uds/nobackup/events/$Npwr/events.dat",
        "trophy2/nobackup/data/$Npwr/TRPTITLE.DAT"
    )
}

# Baixa do console os backups que ainda nao estao neste PC, no mesmo formato
# .zip que o app gera em "Copy to PC" (manifest.json + arquivos de estado).
function Pull-ConsoleBackups($cfg, [string]$SourceDir) {
    $ip = [string]$cfg.ps5Ip
    if (-not $ip) { return 0 }
    $panel = Find-Panel $ip ([int]$cfg.ps5Port)
    if (-not $panel) {
        Write-Log "PS5 nao respondeu em $ip (desligado ou payload parado). Pulando a coleta do console."
        return 0
    }
    try { Add-Type -AssemblyName System.IO.Compression -ErrorAction Stop } catch { }
    try { Add-Type -AssemblyName System.IO.Compression.FileSystem -ErrorAction Stop } catch { }

    $found = @($panel.List -split "`n" | Where-Object { $_.Trim() }).Count
    if ($found -eq 0) {
        Write-Log 'Painel do PS5 respondeu, mas nao ha nenhum backup no console ainda. Crie um backup no painel/app (botao Backup) e ele descera na proxima rodada.'
        return 0
    }
    Write-Log "Backups no console: $found."
    $state = Get-State
    $downloaded = 0
    foreach ($line in ($panel.List -split "`n")) {
        $line = $line.Trim()
        if (-not $line) { continue }
        $p = $line -split '\|'
        if ($p.Count -lt 6) { continue }
        $npwr = $p[0]; $uid = $p[1]; $account = $p[2]; $backup = $p[3]
        if ($npwr -notmatch '^NPWR[0-9A-Z_]+$' -or $uid -notmatch '^[0-9a-fA-F]{8}$' -or $backup -notmatch '^[a-z0-9-]+$') { continue }
        $ps4 = ($p[4] -eq '1'); $game = $p[5]
        if (-not $game) { $game = $npwr }
        $owner = if ($account) { $account } else { $uid }
        if ($backup -eq 'original') {
            $zipName = "{0}_{1}_{2}_original.zip" -f $npwr, $owner, $uid
        } elseif ($backup -eq 'auto') {
            $zipName = "{0}_{1}_{2}_auto.zip" -f $npwr, $owner, $uid
        } else {
            $zipName = "{0}_{1}_{2}_console.zip" -f $npwr, $owner, $backup
        }
        $key = "$npwr|$uid|$backup|$account"
        $zipPath = Join-Path $SourceDir $zipName
        if (Test-Path $zipPath) {
            if (-not $state.ContainsKey($key)) { $state[$key] = $zipName; Save-State $state }
            continue
        }
        if ($state.ContainsKey($key)) { continue }  # ja baixado e depois apagado daqui: nao rebaixa

        $temp = Join-Path ([IO.Path]::GetTempPath()) ("trophy-sync-" + [Guid]::NewGuid().ToString('N'))
        New-Item -ItemType Directory -Path $temp -Force | Out-Null
        try {
            $files = @(); $missing = @()
            foreach ($rel in (Get-StateFiles $npwr $ps4)) {
                $flat = $rel -replace '/', '_'
                $url = "{0}/file?n={1}&u={2}&p={3}&b={4}&f={5}" -f $panel.Base, $npwr, $uid, $(if ($ps4) { 4 } else { 5 }), $backup, $flat
                $local = Join-Path $temp ($rel -replace '/', [IO.Path]::DirectorySeparatorChar)
                $parent = Split-Path -Parent $local
                if (-not (Test-Path $parent)) { New-Item -ItemType Directory -Path $parent -Force | Out-Null }
                try {
                    Invoke-WebRequest -Uri $url -Method Post -Headers @{ 'X-TM' = '1' } -Body '' -UseBasicParsing -TimeoutSec 30 -OutFile $local | Out-Null
                    $files += $rel
                } catch {
                    if (Test-Path $local) { Remove-Item $local -Force }
                    $missing += $rel
                }
            }
            if ($files.Count -eq 0) {
                Write-Log "Backup $backup de $game nao tem arquivos de trofeu. Pulando."
                continue
            }
            $tracker = $false
            $trackerUrl = "{0}/file?n={1}&u={2}&p={3}&b={4}&f=tracker.db" -f $panel.Base, $npwr, $uid, $(if ($ps4) { 4 } else { 5 }), $backup
            try {
                Invoke-WebRequest -Uri $trackerUrl -Method Post -Headers @{ 'X-TM' = '1' } -Body '' -UseBasicParsing -TimeoutSec 30 -OutFile (Join-Path $temp 'tracker.db') | Out-Null
                $tracker = $true
            } catch {
                $t = Join-Path $temp 'tracker.db'
                if (Test-Path $t) { Remove-Item $t -Force }
            }
            $manifest = [ordered]@{
                Game = $game; Npwr = $npwr; User = $uid; Ps4 = $ps4
                Files = $files; Missing = $missing; Tracker = $tracker
                Unlocked = $null; Account = $(if ($account) { $account } else { $null })
            }
            [IO.File]::WriteAllText((Join-Path $temp 'manifest.json'),
                ($manifest | ConvertTo-Json), (New-Object Text.UTF8Encoding($false)))

            $partPath = $zipPath + '.part'
            if (Test-Path $partPath) { Remove-Item $partPath -Force }
            $zipStream = [IO.File]::Open($partPath, [IO.FileMode]::CreateNew)
            try {
                $zip = New-Object IO.Compression.ZipArchive($zipStream, [IO.Compression.ZipArchiveMode]::Create)
                try {
                    $entries = @($files) + @('manifest.json')
                    if ($tracker) { $entries += 'tracker.db' }
                    foreach ($rel in $entries) {
                        $local = Join-Path $temp ($rel -replace '/', [IO.Path]::DirectorySeparatorChar)
                        $entry = $zip.CreateEntry($rel, [IO.Compression.CompressionLevel]::Optimal)
                        $in = [IO.File]::OpenRead($local)
                        try {
                            $out = $entry.Open()
                            try { $in.CopyTo($out) } finally { $out.Dispose() }
                        } finally { $in.Dispose() }
                    }
                } finally { $zip.Dispose() }
            } finally { $zipStream.Dispose() }
            Move-Item $partPath $zipPath -Force
            $state[$key] = $zipName
            Save-State $state
            $downloaded++
            Write-Log "Baixado do PS5: $game ($backup) -> $zipName"
        } catch {
            Write-Log "Falha ao baixar $backup de $game : $($_.Exception.Message)"
        } finally {
            Remove-Item $temp -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
    return $downloaded
}

$cfg = Get-Config
$sourceDir = Get-SourceDir $cfg
$googleRoot = if ($cfg.googleDriveRoot) { [string]$cfg.googleDriveRoot } else { Find-GoogleDriveRoot }
$oneDriveRoot = if ($cfg.oneDriveRoot) { [string]$cfg.oneDriveRoot } else { Find-OneDriveRoot }

if ($DetectOnly) {
    Write-Output "SOURCE=$sourceDir"
    Write-Output "GOOGLE=$googleRoot"
    Write-Output "ONEDRIVE=$oneDriveRoot"
    return
}

$mutex = $null
try {
    $mutex = New-Object Threading.Mutex($false, 'PS5TrophySync')
    if (-not $mutex.WaitOne(0)) {
        Write-Log 'Outra sincronizacao ja esta rodando. Saindo.'
        return
    }
} catch { $mutex = $null }

try {
    if (-not (Test-Path $sourceDir)) { New-Item -ItemType Directory -Path $sourceDir -Force | Out-Null }
    $folders = New-Object System.Collections.Generic.List[string]
    $folders.Add($sourceDir)
    if ($googleRoot -and (Test-Path $googleRoot)) {
        $folders.Add((Join-Path $googleRoot ([string]$cfg.cloudFolder)))
    } else {
        Write-Log 'Google Drive nao encontrado neste PC (instale/entre no Google Drive para computador). Seguindo sem ele.'
    }
    if ($oneDriveRoot -and (Test-Path $oneDriveRoot)) {
        $folders.Add((Join-Path $oneDriveRoot ([string]$cfg.cloudFolder)))
    } else {
        Write-Log 'OneDrive nao encontrado neste PC (entre no OneDrive). Seguindo sem ele.'
    }

    $pulled = Pull-ConsoleBackups $cfg $sourceDir
    $result = Sync-Folders ([string[]]$folders)
    Write-Log ("Pronto. Baixados do PS5: {0}. Copias sincronizadas: {1}. Conflitos guardados: {2}." -f $pulled, $result.Copied, $result.Conflicts)
} finally {
    if ($mutex) { try { $mutex.ReleaseMutex() } catch { }; $mutex.Dispose() }
}
