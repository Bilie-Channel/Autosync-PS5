# PS5 Trophy Sync - janela com todas as funcoes do pacote.
# Visual no padrao do Gerenciador Infinitude: barra lateral, cartoes,
# pilulas de estado e os 3 temas de cores. Cmd sempre oculto.

try {
    Add-Type -Name ConsoleWin -Namespace TrophySync -MemberDefinition '[DllImport("kernel32.dll")] public static extern IntPtr GetConsoleWindow(); [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);'
    [void][TrophySync.ConsoleWin]::ShowWindow([TrophySync.ConsoleWin]::GetConsoleWindow(), 0)
} catch { }
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()
try { [System.Net.WebRequest]::DefaultWebProxy = $null } catch { }

$ScriptDir = $PSScriptRoot
if (-not $ScriptDir) { $ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path }
$SyncScript = Join-Path $ScriptDir 'sync.ps1'
$ConfigFile = Join-Path $ScriptDir 'config.json'
$LogFile = Join-Path (Join-Path $ScriptDir 'logs') 'sync.log'
$TaskName = 'PS5 Trophy Sync'

function Get-ConfigObj {
    $cfg = [ordered]@{ ps5Ip = ''; ps5Port = 2727; cloudFolder = 'PS5-Trophy-Backups'; sourceDir = ''; googleDriveRoot = ''; oneDriveRoot = ''; guiTheme = 'ameixa_noturna' }
    if (Test-Path $ConfigFile) {
        try {
            $json = Get-Content $ConfigFile -Raw -Encoding UTF8 | ConvertFrom-Json
            foreach ($k in @($cfg.Keys)) {
                if ($json.PSObject.Properties.Name -contains $k -and $null -ne $json.$k) { $cfg[$k] = $json.$k }
            }
        } catch { }
    }
    return $cfg
}

function Save-ConfigObj($cfg) {
    [IO.File]::WriteAllText($ConfigFile, ($cfg | ConvertTo-Json), (New-Object Text.UTF8Encoding($false)))
}

function Get-Detected {
    $out = @{ SOURCE = ''; GOOGLE = ''; ONEDRIVE = '' }
    try {
        foreach ($line in (& $SyncScript -DetectOnly)) {
            if ($line -like 'SOURCE=*') { $out.SOURCE = $line.Substring(7) }
            if ($line -like 'GOOGLE=*') { $out.GOOGLE = $line.Substring(7) }
            if ($line -like 'ONEDRIVE=*') { $out.ONEDRIVE = $line.Substring(9) }
        }
    } catch { }
    return $out
}

# Mesmas cores do Gerenciador Infinitude (temas de 22/12/2026).
function C([string]$hex) { return [System.Drawing.ColorTranslator]::FromHtml($hex) }
$script:themes = [ordered]@{
    ameixa_noturna = @{ Name = 'Ameixa noturna'; Lateral = '#201627'; LateralText = '#c9b8dd'; Paper = '#30243e'; Card = '#261b31'; Border = '#4a3a5e'; Text = '#f6eff9'; Muted = '#b9a9c9'; Accent = '#1e9e7a'; AccentHover = '#178463'; Coral = '#ff7a59'; Bad = '#ff8a7a'; LogBg = '#17101f'; LogText = '#ffe9d2'; Field = '#1d1427'; Neutral = '#433058'; NeutralHover = '#4e3866'; PillOkBg = '#1f4d3a'; PillOkText = '#a7e8c8'; PillBadBg = '#5a4325'; PillBadText = '#ffd9a0'; Disabled = '#8d7d9e' }
    azul_infinito  = @{ Name = 'Azul infinito';  Lateral = '#132035'; LateralText = '#b8cbe8'; Paper = '#20314e'; Card = '#18263f'; Border = '#3a5078'; Text = '#eef4ff'; Muted = '#a9bcd8'; Accent = '#1e9e7a'; AccentHover = '#178463'; Coral = '#ff7a59'; Bad = '#ff8a7a'; LogBg = '#0d1728'; LogText = '#ffe9d2'; Field = '#101c30'; Neutral = '#2c456b'; NeutralHover = '#35527f'; PillOkBg = '#1f4d3a'; PillOkText = '#a7e8c8'; PillBadBg = '#574325'; PillBadText = '#ffd9a0'; Disabled = '#8298b5' }
    grafite_quente = @{ Name = 'Grafite quente'; Lateral = '#231f1c'; LateralText = '#d3c4b4'; Paper = '#37302b'; Card = '#2b2622'; Border = '#5a4f46'; Text = '#f8f1e9'; Muted = '#c2b2a2'; Accent = '#2a9d78'; AccentHover = '#218365'; Coral = '#ff8a5c'; Bad = '#ff9682'; LogBg = '#1a1614'; LogText = '#ffe9d2'; Field = '#201b18'; Neutral = '#4d4239'; NeutralHover = '#5a4d42'; PillOkBg = '#274d3d'; PillOkText = '#b2e6ca'; PillBadBg = '#5c4527'; PillBadText = '#ffdda8'; Disabled = '#a08d7c' }
}
$script:themeKey = [string](Get-ConfigObj).guiTheme
if (-not $script:themes.Contains($script:themeKey)) { $script:themeKey = 'ameixa_noturna' }
$script:theme = $script:themes[$script:themeKey]

$form = New-Object System.Windows.Forms.Form
$form.Text = 'Autosync Trophies'
$form.Size = New-Object System.Drawing.Size(920, 660)
$form.MinimumSize = New-Object System.Drawing.Size(820, 560)
$form.StartPosition = 'CenterScreen'
$form.Font = New-Object System.Drawing.Font('Segoe UI', 10)
$form.Tag = 'paper'

# ---------- barra lateral ----------
$sidebar = New-Object System.Windows.Forms.Panel
$sidebar.Dock = 'Left'
$sidebar.Width = 232
$sidebar.Tag = 'lateral'
$form.Controls.Add($sidebar)

$accentBar = New-Object System.Windows.Forms.Panel
$accentBar.Dock = 'Top'
$accentBar.Height = 6
$accentBar.Tag = 'coral'
$sidebar.Controls.Add($accentBar)

$title = New-Object System.Windows.Forms.Label
$title.Text = "Autosync`r`nTrophies"
$title.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 20)
$title.AutoSize = $true
$title.Location = New-Object System.Drawing.Point(20, 26)
$title.Tag = 'text'
$sidebar.Controls.Add($title)

$subtitle = New-Object System.Windows.Forms.Label
$subtitle.Text = 'Backups de troféus do PS5 no Google Drive e no OneDrive'
$subtitle.Font = New-Object System.Drawing.Font('Segoe UI', 9.5)
$subtitle.Size = New-Object System.Drawing.Size(192, 48)
$subtitle.Location = New-Object System.Drawing.Point(20, 96)
$subtitle.Tag = 'lateralText'
$sidebar.Controls.Add($subtitle)

$themeLabel = New-Object System.Windows.Forms.Label
$themeLabel.Text = 'TEMA'
$themeLabel.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 8.5)
$themeLabel.AutoSize = $true
$themeLabel.Location = New-Object System.Drawing.Point(20, 168)
$themeLabel.Tag = 'lateralText'
$sidebar.Controls.Add($themeLabel)

$themeBox = New-Object System.Windows.Forms.ComboBox
$themeBox.DropDownStyle = 'DropDownList'
$themeBox.Size = New-Object System.Drawing.Size(192, 28)
$themeBox.Location = New-Object System.Drawing.Point(20, 190)
$themeBox.Tag = 'field'
foreach ($k in $script:themes.Keys) { [void]$themeBox.Items.Add($script:themes[$k].Name) }
$themeBox.SelectedIndex = @($script:themes.Keys).IndexOf($script:themeKey)
$sidebar.Controls.Add($themeBox)

$sideInfo = New-Object System.Windows.Forms.Label
$sideInfo.Text = "O backup nasce no PS5 ao ativar o ELF, desce para este PC e sobe para as nuvens a cada 5 minutos. Nada é apagado."
$sideInfo.Font = New-Object System.Drawing.Font('Segoe UI', 9.5)
$sideInfo.Size = New-Object System.Drawing.Size(192, 110)
$sideInfo.Location = New-Object System.Drawing.Point(20, 244)
$sideInfo.Tag = 'lateralText'
$sidebar.Controls.Add($sideInfo)

$footer = New-Object System.Windows.Forms.Label
$footer.Text = 'Autosync Trophies v1.2'
$footer.Font = New-Object System.Drawing.Font('Segoe UI', 9)
$footer.AutoSize = $true
$footer.Location = New-Object System.Drawing.Point(20, 596)
$footer.Anchor = 'Bottom,Left'
$footer.Tag = 'lateralText'
$sidebar.Controls.Add($footer)

# ---------- area principal ----------
$main = New-Object System.Windows.Forms.Panel
$main.Dock = 'Fill'
$main.Tag = 'paper'
$form.Controls.Add($main)
$main.BringToFront()

function New-Heading([string]$text, [int]$y) {
    $h = New-Object System.Windows.Forms.Label
    $h.Text = $text
    $h.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 12)
    $h.AutoSize = $true
    $h.Location = New-Object System.Drawing.Point(24, $y)
    $h.Tag = 'text'
    $main.Controls.Add($h)
    return $h
}

[void](New-Heading 'Estado' 18)

function New-Card([string]$name, [int]$x, [int]$y) {
    $card = New-Object System.Windows.Forms.Panel
    $card.Location = New-Object System.Drawing.Point($x, $y)
    $card.Size = New-Object System.Drawing.Size(312, 86)
    $card.Tag = 'card'
    $card.Add_Paint({
        param($sender, $e)
        $pen = New-Object System.Drawing.Pen((C $script:theme.Border), 1)
        $e.Graphics.DrawRectangle($pen, 0, 0, $sender.Width - 1, $sender.Height - 1)
        $pen.Dispose()
    })
    $main.Controls.Add($card)

    $label = New-Object System.Windows.Forms.Label
    $label.Text = $name.ToUpper()
    $label.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 8.5)
    $label.AutoSize = $true
    $label.Location = New-Object System.Drawing.Point(14, 10)
    $label.Tag = 'muted'
    $card.Controls.Add($label)

    $pill = New-Object System.Windows.Forms.Label
    $pill.Text = '...'
    $pill.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 8.5)
    $pill.AutoSize = $true
    $pill.Padding = New-Object System.Windows.Forms.Padding(8, 2, 8, 3)
    $pill.Location = New-Object System.Drawing.Point(216, 8)
    $pill.Anchor = 'Top,Right'
    $card.Controls.Add($pill)

    $value = New-Object System.Windows.Forms.Label
    $value.Text = '...'
    $value.Font = New-Object System.Drawing.Font('Segoe UI', 10.5)
    $value.Size = New-Object System.Drawing.Size(284, 44)
    $value.Location = New-Object System.Drawing.Point(14, 34)
    $value.Tag = 'text'
    $card.Controls.Add($value)

    return @{ Card = $card; Pill = $pill; Value = $value }
}

$cardPs5 = New-Card 'PS5' 24 50
$cardGoogle = New-Card 'Google Drive' 348 50
$cardGoogle.Card.Anchor = 'Top,Left,Right'
$cardOneDrive = New-Card 'OneDrive' 24 148
$cardAuto = New-Card 'Automático' 348 148
$cardAuto.Card.Anchor = 'Top,Left,Right'

[void](New-Heading 'Ações' 252)

function New-Button([string]$text, [bool]$primary, [int]$x, [int]$y, [int]$w) {
    $b = New-Object System.Windows.Forms.Button
    $b.Text = $text
    $b.Size = New-Object System.Drawing.Size($w, 40)
    $b.Location = New-Object System.Drawing.Point($x, $y)
    $b.FlatStyle = 'Flat'
    $b.FlatAppearance.BorderSize = 1
    $b.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 10)
    $b.Cursor = [System.Windows.Forms.Cursors]::Hand
    $b.Tag = $(if ($primary) { 'primary' } else { 'neutral' })
    $b.Add_MouseEnter({
        param($sender, $e)
        if (-not $sender.Enabled) { return }
        if ($sender.Tag -eq 'primary') { $sender.BackColor = C $script:theme.AccentHover }
        else { $sender.BackColor = C $script:theme.NeutralHover }
    })
    $b.Add_MouseLeave({
        param($sender, $e)
        if ($sender.Tag -eq 'primary') { $sender.BackColor = C $script:theme.Accent }
        else { $sender.BackColor = C $script:theme.Neutral }
    })
    $main.Controls.Add($b)
    return $b
}

$btnSync = New-Button 'Sincronizar agora' $true 24 284 312
$btnTest = New-Button 'Testar conexão com o PS5' $false 348 284 312
$btnTest.Anchor = 'Top,Left,Right'
$btnInstall = New-Button 'Ativar automático (5 min)' $false 24 334 200
$btnRemove = New-Button 'Desativar automático' $false 232 334 200
$btnOpenPc = New-Button 'Abrir pasta de backups' $false 440 334 220
$btnOpenPc.Anchor = 'Top,Left,Right'
$btnOpenGoogle = New-Button 'Abrir no Google Drive' $false 24 384 312
$btnOpenOneDrive = New-Button 'Abrir no OneDrive' $false 348 384 312
$btnOpenOneDrive.Anchor = 'Top,Left,Right'

[void](New-Heading 'Configuração' 442)

$ipLabel = New-Object System.Windows.Forms.Label
$ipLabel.Text = 'IP do PS5'
$ipLabel.AutoSize = $true
$ipLabel.Location = New-Object System.Drawing.Point(24, 482)
$ipLabel.Tag = 'muted'
$main.Controls.Add($ipLabel)

$ipBox = New-Object System.Windows.Forms.TextBox
$ipBox.Size = New-Object System.Drawing.Size(170, 28)
$ipBox.Location = New-Object System.Drawing.Point(104, 476)
$ipBox.Font = New-Object System.Drawing.Font('Segoe UI', 11)
$ipBox.BorderStyle = 'FixedSingle'
$ipBox.Tag = 'field'
$main.Controls.Add($ipBox)

$btnSaveIp = New-Button 'Salvar IP' $false 286 472 130

[void](New-Heading 'Agora' 522)

$nowCard = New-Object System.Windows.Forms.Panel
$nowCard.Location = New-Object System.Drawing.Point(24, 550)
$nowCard.Size = New-Object System.Drawing.Size(636, 64)
$nowCard.Anchor = 'Top,Left,Right'
$nowCard.Tag = 'card'
$nowCard.Add_Paint({
    param($sender, $e)
    $pen = New-Object System.Drawing.Pen((C $script:theme.Border), 1)
    $e.Graphics.DrawRectangle($pen, 0, 0, $sender.Width - 1, $sender.Height - 1)
    $pen.Dispose()
})
$main.Controls.Add($nowCard)

$nowDot = New-Object System.Windows.Forms.Label
$nowDot.Text = [char]0x25CF
$nowDot.Font = New-Object System.Drawing.Font('Segoe UI', 12)
$nowDot.AutoSize = $true
$nowDot.Location = New-Object System.Drawing.Point(16, 18)
$nowDot.Tag = 'dot'
$nowCard.Controls.Add($nowDot)

$nowLabel = New-Object System.Windows.Forms.Label
$nowLabel.Text = 'Pronto.'
$nowLabel.Font = New-Object System.Drawing.Font('Segoe UI', 11.5)
$nowLabel.Size = New-Object System.Drawing.Size(560, 48)
$nowLabel.Location = New-Object System.Drawing.Point(44, 10)
$nowLabel.Anchor = 'Top,Left,Right'
$nowLabel.Tag = 'text'
$nowCard.Controls.Add($nowLabel)

# ---------- tema ----------
function Apply-ThemeTo($controls) {
    $th = $script:theme
    foreach ($ctl in $controls) {
        switch ([string]$ctl.Tag) {
            'paper' { $ctl.BackColor = C $th.Paper; $ctl.ForeColor = C $th.Text }
            'lateral' { $ctl.BackColor = C $th.Lateral }
            'coral' { $ctl.BackColor = C $th.Coral }
            'card' { $ctl.BackColor = C $th.Card; $ctl.Invalidate() }
            'text' { $ctl.ForeColor = C $th.Text; $ctl.BackColor = [System.Drawing.Color]::Transparent }
            'muted' { $ctl.ForeColor = C $th.Muted; $ctl.BackColor = [System.Drawing.Color]::Transparent }
            'lateralText' { $ctl.ForeColor = C $th.LateralText; $ctl.BackColor = [System.Drawing.Color]::Transparent }
            'field' { $ctl.BackColor = C $th.Field; $ctl.ForeColor = C $th.Text }
            'dot' { $ctl.ForeColor = C $th.Accent; $ctl.BackColor = [System.Drawing.Color]::Transparent }
            'primary' {
                $ctl.BackColor = C $th.Accent; $ctl.ForeColor = [System.Drawing.Color]::White
                $ctl.FlatAppearance.BorderColor = C $th.Accent
            }
            'neutral' {
                $ctl.BackColor = C $th.Neutral; $ctl.ForeColor = C $th.Text
                $ctl.FlatAppearance.BorderColor = C $th.Border
            }
        }
        if ($ctl.Controls -and $ctl.Controls.Count -gt 0) { Apply-ThemeTo $ctl.Controls }
    }
}

function Set-Pill($pill, [string]$text, [bool]$ok) {
    $pill.Text = $text
    if ($ok) {
        $pill.BackColor = C $script:theme.PillOkBg
        $pill.ForeColor = C $script:theme.PillOkText
    } else {
        $pill.BackColor = C $script:theme.PillBadBg
        $pill.ForeColor = C $script:theme.PillBadText
    }
    $pill.Left = $pill.Parent.Width - $pill.Width - 12
}

$script:detected = $null
$script:job = $null

function Add-Log([string]$text) {
    $nowLabel.Text = $text
}

function Refresh-Log {
    if ($script:job) {
        $elapsed = [int]((Get-Date) - $script:jobStart).TotalSeconds
        $phase = 'Sincronizando...'
        if (Test-Path $LogFile) {
            $last = Get-Content $LogFile -Tail 1 -Encoding UTF8 -ErrorAction SilentlyContinue
            if ($last -match '^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\s+(.+)$') { $phase = $Matches[1] }
        }
        $nowLabel.Text = "$phase (${elapsed}s)"
        if ($elapsed -gt 180) {
            Stop-Job $script:job -ErrorAction SilentlyContinue
            Remove-Job $script:job -Force -ErrorAction SilentlyContinue
            $script:job = $null
            $btnSync.Enabled = $true
            $btnSync.Text = 'Sincronizar agora'
            $nowLabel.Text = 'A sincronização demorou demais e foi interrompida. Confira se o PS5 está ligado com o payload rodando e tente de novo.'
        }
        return
    }
    if (-not (Test-Path $LogFile)) { return }
    $lines = Get-Content $LogFile -Tail 30 -Encoding UTF8 -ErrorAction SilentlyContinue
    foreach ($line in @($lines | Select-Object -Last 30)) {
        if ($line -match '^(\d{4}-\d{2}-\d{2}) (\d{2}:\d{2}):\d{2}\s+Pronto\. Baixados do PS5: (\d+)\. Copias sincronizadas: (\d+)\.') {
            $script:lastSync = "Última sincronização às $($Matches[2]): $($Matches[3]) baixado(s) do PS5, $($Matches[4]) cópia(s) para a nuvem. O automático seguirá a cada 5 minutos."
        }
    }
    if ($script:lastSync -and $nowLabel.Text -notmatch '^(PS5|IP|Automático|Sincronizando|Falha|O automático)') {
        $nowLabel.Text = $script:lastSync
    }
}

function Refresh-Status {
    $cfg = Get-ConfigObj
    if ($ipBox.Text -eq '' -and $cfg.ps5Ip) { $ipBox.Text = [string]$cfg.ps5Ip }
    $script:detected = Get-Detected
    $d = $script:detected
    $count = 0
    if ($d.SOURCE -and (Test-Path $d.SOURCE)) {
        $count = @(Get-ChildItem $d.SOURCE -Filter '*.zip' -File -ErrorAction SilentlyContinue).Count
    }
    if ($cfg.ps5Ip) {
        $cardPs5.Value.Text = "$($cfg.ps5Ip)`r`n$count backup(s) neste PC"
        Set-Pill $cardPs5.Pill 'configurado' $true
    } else {
        $cardPs5.Value.Text = "IP não configurado`r`nsó sincroniza a pasta do PC"
        Set-Pill $cardPs5.Pill 'sem IP' $false
    }
    if ($d.GOOGLE) {
        $cardGoogle.Value.Text = $d.GOOGLE
        Set-Pill $cardGoogle.Pill 'ligado' $true
        $btnOpenGoogle.Enabled = $true
    } else {
        $cardGoogle.Value.Text = 'Instale/entre no Google Drive para computador'
        Set-Pill $cardGoogle.Pill 'não encontrado' $false
        $btnOpenGoogle.Enabled = $false
    }
    if ($d.ONEDRIVE) {
        $cardOneDrive.Value.Text = $d.ONEDRIVE
        Set-Pill $cardOneDrive.Pill 'ligado' $true
        $btnOpenOneDrive.Enabled = $true
    } else {
        $cardOneDrive.Value.Text = 'Entre no OneDrive neste PC'
        Set-Pill $cardOneDrive.Pill 'não encontrado' $false
        $btnOpenOneDrive.Enabled = $false
    }
    $task = Get-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue
    if ($task) {
        $cardAuto.Value.Text = "A cada 5 minutos`r`ne ao entrar no Windows"
        Set-Pill $cardAuto.Pill 'ligado' $true
    } else {
        $cardAuto.Value.Text = "Use Ativar automático`r`npara sincronizar sozinho"
        Set-Pill $cardAuto.Pill 'desligado' $false
    }
    Refresh-Log
}

$themeBox.Add_SelectedIndexChanged({
    $key = @($script:themes.Keys)[$themeBox.SelectedIndex]
    if ($key -ne $script:themeKey) {
        $script:themeKey = $key
        $script:theme = $script:themes[$key]
        Apply-ThemeTo @($form)
        $cfg = Get-ConfigObj
        $cfg.guiTheme = $key
        Save-ConfigObj $cfg
        Refresh-Status
    }
})

$btnSaveIp.Add_Click({
    $ip = $ipBox.Text.Trim()
    if ($ip -and $ip -notmatch '^\d{1,3}(\.\d{1,3}){3}$') {
        [System.Windows.Forms.MessageBox]::Show('IP inválido.', 'Autosync Trophies') | Out-Null
        return
    }
    $cfg = Get-ConfigObj
    $cfg.ps5Ip = $ip
    Save-ConfigObj $cfg
    Add-Log "IP salvo: $ip"
    Refresh-Status
})

$btnTest.Add_Click({
    $cfg = Get-ConfigObj
    $ip = $ipBox.Text.Trim()
    if (-not $ip) { $ip = [string]$cfg.ps5Ip }
    if (-not $ip) {
        [System.Windows.Forms.MessageBox]::Show('Informe o IP do PS5 primeiro.', 'Autosync Trophies') | Out-Null
        return
    }
    $form.Cursor = [System.Windows.Forms.Cursors]::WaitCursor
    try {
        $found = $false
        for ($port = [int]$cfg.ps5Port; $port -lt ([int]$cfg.ps5Port + 11) -and -not $found; $port++) {
            try {
                $resp = Invoke-WebRequest -Uri ("http://{0}:{1}/allbackups" -f $ip, $port) -Method Post `
                    -Headers @{ 'X-TM' = '1' } -Body '' -UseBasicParsing -TimeoutSec 2
                $valid = @(([string]$resp.Content -split "`n") | Where-Object { $_ -match '^NPWR[0-9A-Z]{5}_[0-9]{2}\|' })
                if ($valid.Count -gt 0 -or [string]::IsNullOrWhiteSpace([string]$resp.Content)) {
                    $found = $true
                    if ($valid.Count -eq 0) {
                        Add-Log "PS5 respondeu na porta $port, mas não há nenhum backup no console ainda."
                    } else {
                        Add-Log "PS5 respondeu na porta $port com $($valid.Count) backup(s) no console."
                    }
                }
            } catch { }
        }
        if (-not $found) {
            Add-Log "PS5 não respondeu em $ip. Confira se o payload está rodando e se o IP está certo."
        }
    } finally {
        $form.Cursor = [System.Windows.Forms.Cursors]::Default
    }
})

$btnSync.Add_Click({
    if ($script:job) { return }
    $btnSync.Enabled = $false
    $btnSync.Text = 'Sincronizando...'
    Add-Log 'Sincronizando...'
    $script:jobStart = Get-Date
    $script:job = Start-Job -ScriptBlock {
        param($path)
        Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force
        & $path
    } -ArgumentList $SyncScript
})

$btnInstall.Add_Click({
    try {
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
        Register-ScheduledTask -TaskName $TaskName -Action $action -Trigger @($logon, $daily) `
            -Settings $settings -Principal $principal -Force | Out-Null
        Add-Log 'Automático ativado: sincronizará a cada 5 minutos.'
    } catch {
        Add-Log "Falha ao ativar o automático: $($_.Exception.Message)"
    }
    Refresh-Status
})

$btnRemove.Add_Click({
    try {
        Unregister-ScheduledTask -TaskName $TaskName -Confirm:$false -ErrorAction Stop
        Add-Log 'Automático desativado. Nenhum backup foi apagado.'
    } catch {
        Add-Log 'O automático já estava desativado.'
    }
    Refresh-Status
})

function Open-Folder([string]$path) {
    if (-not $path) { return }
    if (-not (Test-Path $path)) { New-Item -ItemType Directory -Path $path -Force | Out-Null }
    Start-Process explorer.exe $path
}

$btnOpenPc.Add_Click({ if ($script:detected) { Open-Folder $script:detected.SOURCE } })
$btnOpenOneDrive.Add_Click({
    if ($script:detected -and $script:detected.ONEDRIVE) {
        Open-Folder (Join-Path $script:detected.ONEDRIVE ([string](Get-ConfigObj).cloudFolder))
    }
})
$btnOpenGoogle.Add_Click({
    if ($script:detected -and $script:detected.GOOGLE) {
        Open-Folder (Join-Path $script:detected.GOOGLE ([string](Get-ConfigObj).cloudFolder))
    }
})

$timer = New-Object System.Windows.Forms.Timer
$timer.Interval = 3000
$timer.Add_Tick({
    if ($script:job) {
        Refresh-Log
        if ($script:job -and $script:job.State -in 'Completed', 'Failed', 'Stopped') {
            Receive-Job $script:job -ErrorAction SilentlyContinue | Out-Null
            Remove-Job $script:job -Force -ErrorAction SilentlyContinue
            $script:job = $null
            $btnSync.Enabled = $true
            $btnSync.Text = 'Sincronizar agora'
            Refresh-Status
        }
    }
})
$timer.Start()

Apply-ThemeTo @($form)
$form.Add_Shown({ Refresh-Status })
[void]$form.ShowDialog()
