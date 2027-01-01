# Autosync PS5 v1.6.4

## Correção da v1.6.4 — listas carregando

- Troféus e saves voltaram a carregar depois de trocar o idioma (e na
  abertura do painel): o servidor anunciava a versão antiga e o painel
  recarregava a página no meio da carga, em ciclo. Versão agora tem
  fonte única, com conferência no build.

## Correção da v1.6.2/v1.6.3 — seletor de idioma

- O idioma escolhido manualmente nas Configurações (English, Español,
  العربية etc.) agora **aplica de verdade** e fica salvo. Antes a escolha
  não salvava e o painel voltava ao idioma do console.
- Trocar o idioma não fecha mais as Configurações.

## Novidade da v1.6.1 — árabe (العربية) com RTL

- Painel inteiro em **árabe**, com layout espelhado da direita para a
  esquerda. Console em árabe abre em árabe no automático, e **العربية**
  está no seletor de idioma das Configurações.
- Nome do jogo e tipo no nome do arquivo em árabe
  (`... - جوائز.zip`, `... - حفظ.zip`); backups antigos em qualquer
  idioma continuam reconhecidos.

## Novidade da v1.6 — idioma do console

- Painel, notificações, status e diálogos no **idioma configurado no PS5**: português, inglês, espanhol, francês, alemão, italiano e japonês (outros idiomas caem para inglês no painel).
- **Seletor de idioma nas Configurações**: Automático (língua do console) ou idioma fixo, salvo no console.
- Nome do jogo e tipo no nome do arquivo de backup na língua do console/escolhida; backups antigos em qualquer idioma continuam reconhecidos.


- **Nome dos backups legível**: os arquivos novos no Drive agora se chamam
  pelo jogo — por exemplo
  `Marvel's Spider-Man - PPSA01467 - 2026-12-31 - 18h29 - save.zip` e
  `... - troféus.zip`. Backups com o nome antigo continuam valendo e não
  são reenviados: o programa reconhece os dois formatos.
- **Logo e banner novos** no painel, na notificação, no atalho na tela
  inicial do PS5, no README e na página do projeto.

- **Correção importante: conquista nova agora cria backup automático.**
  A detecção passou a enxergar a contagem de desbloqueados do jogo e a
  verificação se repete a cada 5 minutos com o payload ativo — desbloqueou
  jogando, o backup datado sobe para o Drive sozinho, sem reiniciar e sem
  duplicar.
- Restauração de save simplificada: sem tentativa de criar slot do zero, sem registro no `savedata.db` e sem gravação/conferência do PS5PARAM. Como abrir o jogo uma vez é requisito, restaurar usa só o slot existente, com conferência de hash e backup de segurança antes.

Backup automático dos **troféus e dos saves** do seu PS5, sincronizado com o
Google Drive. Ativou o payload, ele faz backup do que mudou e envia para a
sua própria conta — sem duplicar e sem apagar nada. Troféus e saves sempre
separados: pastas, abas e contagens próprias.

> **Novo nome:** o programa agora se chama **Autosync PS5** (antes Autosync
> Trophies), porque cuida de troféus **e** saves. Pastas do Drive e backups
> existentes continuam valendo, sem fazer nada.

## Novidades desde a v1.0.1

### Saves dos jogos
- **Backup automático de saves ao ativar**, igual aos troféus: verifica
  todos os jogos e perfis, só cria e envia para a pasta `PS5-Save-Backups`
  do Drive o que mudou, nunca apaga nada e pula jogo em execução.
- Backup portátil de cada save, pensado para formatação e troca de console,
  com backup de segurança antes de restaurar e re-assinatura para a conta
  atual.
- **Restaurar todos** também nos saves, e apagar backup pelo painel
  (console e Drive), com confirmação.
- Nome e imagem reais dos jogos, snapshots internos do sistema ignorados.

> **Para restaurar seu Save, abra o jogo ao menos uma vez.** Sem nenhum save
> do jogo no console, o jogo não reconhece o save restaurado — por isso esse
> passo é obrigatório depois de formatar ou trocar de console.

### Painel refeito
- Troféus e Saves com a **mesma cara**: mesmo cabeçalho, busca, filtro de
  perfil, ordenação, linhas de jogo na mesma altura, imagem do jogo e
  resumo (progresso ou slots/tamanho, backups e último backup).
- Sem abas de modo: cada jogo tem **Criar backup** e **Restaurar backup** na
  frente dele; restaurar abre um pop-up com os backups daquele jogo.
- Lista de conquistas com apresentação nova: cor da raridade
  (platina/ouro/prata/bronze), bloqueado esmaecido e data de desbloqueio.
- Textos curtos, diálogos só de confirmação, cabeçalho fixo e estável,
  horário sempre na hora local do console.
- **L1/R1 trocam de aba** (Troféus → Saves → Nuvem) pelo voltar/avançar do
  navegador do PS5; cursor nativo, sem seleção fantasma.
- Logo novo no painel, na notificação e no atalho na tela inicial do PS5.
- Nome e versão no arquivo e embutidos no ELF, para aparecer certo no
  payload manager: `autosync_ps5_v1.6.elf`.

### Continua igual
- Google Drive por QR code, zero configuração; pastas `PS5-Trophy-Backups`
  e `PS5-Save-Backups` na sua conta, escopo `drive.file` (só enxerga o que
  ele mesmo cria), tokens só no console.
- Só backup e restauração: nenhuma função de editar troféus.
- Funciona com DNS de jailbreak que bloqueia `*.googleapis.com`
  (DNS-over-HTTPS).

## Como usar

1. Baixe o **`autosync_ps5_v1.6.elf`** desta release e envie para o PS5
   pelo seu payload manager.
2. Abra o painel pelo atalho na tela inicial ou pelo endereço mostrado na
   notificação.
3. Na aba **Nuvem**, escaneie o QR code e aprove na sua conta Google.
4. **Coloque o ELF no autoloader** do seu desbloqueio: assim ele sincroniza
   sozinho a cada desbloqueio, sem abrir nada. O painel só é necessário na
   primeira conexão pelo QR code e quando você quiser restaurar um backup.
5. Pronto: a cada ativação troféus e saves que mudaram sobem sozinhos, e os troféus continuam sendo verificados a cada 5 minutos.

## Avisos

- Use por sua conta e risco. Jailbreak sempre envolve risco, inclusive de
  banimento da PSN. Troféus já sincronizados com a PSN não são alterados
  por backup/restauração.
- Faça um primeiro backup completo e confira as pastas no Drive antes de
  confiar a recuperação a ele.

---

*Autosync PS5, criado por **Bilie**, baseado no
[PS5 Trophy Manager](https://github.com/tmghd272/PS5-Trophy-Manager) de
TMGHD272. Licença GPL-3.0. Histórico completo no `CHANGELOG.md`.*
