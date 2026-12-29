# Autosync Trophies v1.0.1

**Backup automático dos troféus do seu PS5, sincronizado com o Google Drive.**
*criado por Bilie — baseado no Trophy Manager de TMGHD272 (GPL-3.0)*

Baixe o `autosync_trophies.elf` abaixo, envie para o PS5 pela porta 9021 e
abra o painel em `http://IP-DO-PS5:2727`. Na aba **Nuvem**, toque em
**Conectar Google**, escaneie o QR com o celular e aprove na sua conta.
Pronto: a cada ativação ele faz backup dos jogos que mudaram e envia os
novos para a pasta `PS5-Trophy-Backups` do seu Drive, sem duplicar e sem
apagar nada.

## Destaques

- Backup automático de todos os jogos e perfis ao ativar, só do que mudou
- Google Drive por QR code, conexão única, zero configuração
- **Restaurar todos**: o backup mais recente de cada jogo, em sequência,
  com progresso e resumo — para console novo ou formatado
- Backup/restauração manual, biblioteca com exportar/importar `.zip`
- Painel em português brasileiro, três temas de cores, TV e celular
- Sem nenhuma função de editar/desbloquear troféus: só backup e restauração
- Funciona mesmo com DNS de jailbreak que bloqueia `*.googleapis.com`
  (resolução via DNS-over-HTTPS, certificado validado normalmente)
- Privacidade: escopo `drive.file` (só os arquivos que ele cria), tokens
  só no seu console, nenhum servidor nosso

## Requisitos

PS5 com jailbreak + payload loader na porta 9021, conta Google, celular ou
PC na mesma rede.

Use por sua conta e risco: jailbreak envolve risco, inclusive de banimento
da PSN. Código-fonte e licença GPL-3.0 neste repositório.
