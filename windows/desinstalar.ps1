# Remove so a tarefa agendada. Backups, config e logs ficam onde estao.
$ErrorActionPreference = 'Stop'
try {
    Unregister-ScheduledTask -TaskName 'PS5 Trophy Sync' -Confirm:$false
    Write-Host 'Tarefa "PS5 Trophy Sync" removida. A sincronizacao automatica parou.'
} catch {
    Write-Host 'A tarefa "PS5 Trophy Sync" nao estava instalada.'
}
Write-Host 'Nenhum backup foi apagado (PC, Google Drive e OneDrive intactos).'
