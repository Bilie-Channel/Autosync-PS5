<p align="center"><img src="assets/logo.png" alt="Logo do Autosync PS5" width="170"></p>

# Autosync PS5

**Backup automático dos troféus e dos saves do seu PS5, sincronizado com o Google Drive.**

*criado por Bilie — baseado no [Trophy Manager](https://github.com/tmghd272/PS5-Trophy-Manager) de TMGHD272 (GPL-3.0)*

Toda vez que você ativa o Autosync PS5 no console, ele faz backup dos
troféus e dos saves de todos os jogos que mudaram desde a última vez e envia
os backups novos para a **sua própria conta do Google Drive**, sem duplicar e
sem apagar nada. Troféus e saves ficam sempre separados: pastas, abas e
contagens próprias.

É um programa só de **backup e restauração**: não desbloqueia, não zera e não
edita troféu nenhum.

## O que ele faz

- **Backup automático ao ativar** — troféus e saves de todos os jogos e
  perfis, só os que mudaram (sem duplicar backup igual, sem apagar nada;
  jogo em execução é pulado nos saves).
- **Google Drive por QR code** — conecte uma única vez escaneando o QR com o
  celular e aprovando na sua conta. Sem digitar senha no console, sem
  configurar nada.
- **Envio automático** — os backups novos sobem para as pastas
  `PS5-Trophy-Backups` (troféus) e `PS5-Save-Backups` (saves) do seu Drive
  logo após o backup automático, e quando você tocar em *Sincronizar com a
  nuvem agora*.
- **Restaurar todos** — restaura o backup mais recente de cada jogo em
  sequência, com progresso, cancelar e resumo final. Feito para console
  novo ou formatado.
- **Backup e restauração manual** por jogo, biblioteca de backups com
  exportar/importar em `.zip`.
- **Saves dos jogos** — backup portátil de cada save, com botões
  Criar backup / Restaurar backup e apagar backup (console e Drive).
  **Para restaurar seu Save, abra o jogo ao menos uma vez**: sem nenhum
  save do jogo no console, o jogo não reconhece o save restaurado.
- **Painel web em português brasileiro**, com três temas (Azul infinito,
  Ameixa noturna e Grafite quente), pensado para TV e celular.
- **Sincronizador para Windows** (pasta `windows/`): mantém uma cópia dos
  backups no PC, no Google Drive e no OneDrive, com janela própria.

## Requisitos

- PS5 com jailbreak e um carregador de payloads (payload loader) escutando
  na porta **9021**.
- Uma conta Google com Google Drive.
- Celular ou computador na mesma rede para abrir o painel e aprovar o login.

## Instalação

1. Baixe o `autosync_ps5_v1.4.8.elf` na página de **Releases** deste
   repositório.
2. Envie o ELF para o PS5 pela porta **9021**, do mesmo jeito que você
   envia qualquer payload. Aparecerá a notificação
   **"Autosync PS5 v1.4.8"** no console.
3. No celular ou computador, abra o painel em `http://IP-DO-PS5:2727`
   (troque pelo IP do seu console; a porta pode subir para 2728+ se a 2727
   estiver ocupada).
4. Vá na aba **Nuvem** e toque em **Conectar Google**. Escaneie o QR code
   com o celular, confira o código e aprove o acesso na sua conta.
5. Pronto. O backup automático já rodou na ativação e os backups novos
   sobem para a pasta `PS5-Trophy-Backups` do seu Drive.

**Coloque o ELF no autoloader** do seu desbloqueio: assim ele sincroniza
sozinho a cada desbloqueio, sem abrir nada. O painel só é necessário na
primeira conexão pelo QR code e quando você quiser restaurar um backup.
Nas próximas ativações não precisa fazer nada: backup do que mudou e envio
do que é novo acontecem sozinhos.

## Uso

- **Jogos** — lista com capas e progresso; toque num jogo para ver os
  troféus e fazer backup manual.
- **Backups** — biblioteca de todos os backups; restaure, exclua, exporte
  ou importe. O botão **Restaurar todos** restaura o mais recente de cada
  jogo de uma vez (pede confirmação antes).
- **Saves** — saves de cada jogo/perfil, Criar backup / Restaurar backup.
  Para restaurar seu Save, abra o jogo ao menos uma vez.
- **Nuvem** — conta Google conectada, estado da sincronização e o botão
  *Sincronizar com a nuvem agora*.
- **Configurações** — tema do painel, teste de conexão e parar o payload.

## Privacidade

- No Google Drive o aplicativo usa o escopo **`drive.file`**: ele só
  enxerga e gerencia os arquivos e a pasta que ele mesmo cria. Não lê, não
  altera e não apaga nenhum outro arquivo da sua conta.
- Os backups ficam na **sua** conta do Drive. Os tokens de acesso ficam
  guardados **somente no seu console**.
- Não existe servidor do Autosync PS5: o desenvolvedor não recebe,
  não armazena e não tem acesso a nenhum dado seu.
- Você pode desconectar a conta a qualquer momento na aba Nuvem, e revogar
  o acesso nas configurações de segurança da sua conta Google.

## Perguntas frequentes

**A linha da nuvem diz "0 enviados". Deu erro?**
Não: significa que nada mudou desde a última sincronização. Só sobe backup
novo.

**Meu DNS do jailbreak bloqueia os domínios do Google. Funciona?**
Funciona. Alguns setups de DNS filtram `*.googleapis.com`; o Autosync
PS5 resolve esses domínios via DNS-over-HTTPS e conecta direto no IP,
com o certificado validado normalmente. Você não precisa mudar nada na rede.

**Formatei o console. Como restauro um save?**
Abra o jogo uma vez e gere um save antes; depois restaure o backup pela
aba Saves. Sem nenhum save do jogo no console, o jogo não reconhece o save
restaurado — por isso esse passo é obrigatório.

**Ele edita ou desbloqueia troféus?**
Não. As funções de edição do projeto original foram removidas, inclusive
por dentro: só backup e restauração.

**Preciso do sincronizador do Windows?**
Não, ele é opcional. Serve para quem quer uma cópia dos backups no PC (e
no OneDrive) além do Drive.

**Os backups são compatíveis com o Trophy Manager original?**
Sim, mesmo formato e mesma pasta no console. Os `.zip` enviados ao Drive
seguem o mesmo padrão do aplicativo de PC.

## Avisos

- Use por sua conta e risco. Jailbreak sempre envolve risco, inclusive de
  banimento da PSN, como já avisado no projeto original. Troféus já
  sincronizados com a PSN não são alterados por backup/restauração.
- Faça um primeiro backup completo e confira a pasta no Drive antes de
  confiar a recuperação a ele.

## Créditos e licença

Autosync PS5, criado por **Bilie**, é um fork do
[PS5 Trophy Manager](https://github.com/tmghd272/PS5-Trophy-Manager) de
**TMGHD272**: a leitura de troféus, o backup e a restauração vêm do projeto
original. Por cima foram adicionados o backup automático ao ativar, o backup de saves, o login
por QR e o envio ao Google Drive, o *Restaurar todos*, a remoção das
funções de edição, o painel em português e o visual novo.

Distribuído sob a licença **GPL-3.0** (arquivo `LICENSE`), como o projeto
original. O código-fonte do payload está na pasta `payload/`
(veja `payload/README-compilar.md` para compilar).
