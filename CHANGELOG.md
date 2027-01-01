# Histórico de versões — Autosync PS5

## v1.7
- **Listas voltaram a carregar — base v1.5 + tradução mínima**: a tradução foi refeita sobre os caminhos de carga da v1.5 (última funcional), sem tocar neles. Removidos o observador de mutações que retraduzia a tela a cada mudança, a retradução do painel inteiro a cada poll de status, a fila de cargas e o recarregamento por versão — era esse conjunto que travava o navegador do PS5 e impedia troféus e saves de carregarem. Agora a tradução é uma passada ao abrir, uma ao trocar o idioma (no lugar, sem recarregar as listas) e uma após cada lista renderizar. Seletor Automático (língua do console) + manual, GUI e nomes de jogos/arquivos no idioma, árabe RTL mantido

## v1.6.4
- **Correção: listas de troféus e saves não carregavam** — o servidor anunciava a versão antiga (v1.6.2) no `/time` e o painel, vendo versão diferente da sua, recarregava a página no meio da carga das listas, em ciclo. Agora a versão tem fonte única no código (`AUTOSYNC_VERSION`), o build confere que painel e servidor batem e falha se divergirem, e o painel nunca recarrega duas vezes para a mesma versão. Tradução do painel também ficou mais leve (tabela pré-ordenada e cache) para o navegador do PS5

## v1.6.3
- **Correção: listas não carregavam após trocar o idioma** — troféus e saves recarregavam ao mesmo tempo e travavam um ao outro; agora as cargas entram numa fila única, uma de cada vez, com nova tentativa automática se falhar

## v1.6.2
- **Correção: seletor manual de idioma não aplicava** — a escolha nas Configurações chegava ao servidor com um `?` grudado no valor (`set=en?`), era rejeitada como inválida e nunca salvava; o painel voltava sempre ao idioma do console. Corrigido o envio, o servidor também tolera o `?`, a tradução aplica na hora **sem recarregar a página** (as Configurações não fecham mais ao trocar o idioma) e voltar ao português restaura os textos originais

## v1.6.1
- **Árabe (العربية) completo com layout RTL**: painel inteiro traduzido para árabe e espelhado da direita para a esquerda (`dir=rtl`: barra lateral, menus, botões e cartões no sentido árabe, cursor nativo intacto). Console em árabe (id `ar-SA`) já abre em árabe no Automático; **العربية** também entrou no seletor de idioma das Configurações, e a escolha manual continua sobrepondo o automático
- **Nomes em árabe**: nome do jogo lido primeiro em árabe no `param.json`/`tropmeta_ar-SA.json`, depois inglês/português brasileiro/padrão do jogo; tipo no nome do arquivo em árabe (`... - جوائز.zip`, `... - حفظ.zip`, segurança `... - حفظ - أمان.zip`), e o reconhecedor de backups aceita os nomes em árabe (e os de segurança em todos os idiomas) para listar, restaurar e apagar

## v1.6
- **Idioma sempre do console**: o Autosync lê o idioma configurado no PS5 (`sceSystemServiceParamGetInt`) e usa esse idioma no painel, nas notificações, nos status, nos diálogos e nos nomes dos jogos/arquivos de backup. Painel traduzido para português, inglês, espanhol, francês, alemão, italiano e japonês; outros idiomas do console caem para inglês no painel (estrutura pronta para novas línguas), mas o nome do jogo continua na língua exata do console
- **Seletor de idioma nas Configurações**: primeira opção **Automático (língua do console)**, depois Português (Brasil), Português, English, Español, Français, Deutsch, Italiano e 日本語. A escolha fica salva no console e vale para o painel e para os nomes dos jogos/arquivos
- **Nome do jogo na língua do console**: o `param.json` é lido primeiro no idioma do console (ou no escolhido), depois em inglês, depois em português brasileiro, depois no idioma padrão do jogo. O tipo no nome do arquivo também segue o idioma (`troféus`/`trophies`/`trofeos`/`trophées`/`Trophäen`/`trofei`/`トロフィー`, `save`/`guardado`/`sauvegarde`/`Speicherstand`/`salvataggio`/`セーブ`); backups com nome em qualquer idioma continuam reconhecidos, restauráveis e apagáveis

## v1.5
- **Nome dos backups legível**: os zips novos de troféus e saves agora se chamam pelo jogo — `Marvel's Spider-Man - PPSA01467 - 2026-12-31 - 18h29 - save.zip` e `... - troféus.zip` (nome do jogo, código do jogo PPSA/CUSA, data, hora e tipo; backup de segurança: `... - save - segurança.zip`). Acentos ficam; só caracteres inválidos em nome de arquivo saem. Colisão no mesmo minuto ganha irmão com segundos (`18h29m53`). Nos troféus, o código do jogo vem do `npbind.dat`; sem código resolvível, usa o NPWR
- **Compatibilidade com os nomes antigos**: backups antigos (`NPWR..._console.zip`, `PPSA..._<perfil>_<data>.zip`) continuam listados, restauráveis e apagáveis; o manifesto de upload e o Drive reconhecem nome novo e antigo, então o mesmo backup **não sobe de novo** só porque o nome mudou. Nos saves, jogo/perfil de cada backup vêm do manifesto do próprio zip

## v1.4.9
- **Logo e banner novos**: ícone novo (troféu dourado com símbolos PlayStation, nuvem e setas de sincronização) na notificação do PS5, no atalho na tela inicial, na barra lateral e no favicon do painel; banner novo no topo do README e da página do projeto. O atalho se reinstala sozinho na primeira ativação para trocar o ícone

## v1.4.8
- **Correção: conquista nova não criava backup automático de troféus** — duas causas corrigidas: (1) a detecção de mudança agora inclui a linha do jogo no `tracker.db` (contagens de desbloqueados + progresso, não o banco inteiro), que é onde a conquista aparece primeiro, mesmo se os arquivos de estado ainda não mudaram; backup existente só conta como igual se arquivos **e** linha do tracker forem iguais, então desbloqueio só no tracker cria backup datado novo e sobe para o Drive, sem duplicar na rodada seguinte e sem recriar tudo na migração do hash antigo; (2) a verificação de troféus agora se repete a cada 5 minutos com o payload residente (antes só na ativação: com o ELF no autoloader, conquista durante o jogo só era vista ao reiniciar/reativar). Tracker ocupado ou estado ainda mudando pula sem gravar nada e tenta de novo na rodada seguinte
- Notificação de ativação agora mostra a versão atual (estava fixa em v1.4.2-test no código)

## v1.4.7
- **Restauração de save simplificada**: removidos a tentativa de criar slot do zero, o registro no `savedata.db` e a gravação/conferência do PS5PARAM — código morto desde que abrir o jogo uma vez virou requisito. Restaurar usa só o slot existente, mantendo a conferência de hash do backup, o backup de segurança antes de restaurar e o aviso "Para restaurar seu Save, abra o jogo ao menos uma vez." quando não há save no console

## v1.4.6
- Configurações sem "(GPL-3.0)" no crédito, igual à barra lateral — nenhuma menção à licença na interface do painel (licença e crédito seguem no README e no arquivo LICENSE do repositório)

## v1.4.5
- **Linhas de jogo com a mesma altura em Troféus e Saves**: altura fixa idêntica da linha (92px, 108px na TV), mesmo tamanho de ícone, linhas de texto com altura fixa e botões Criar/Restaurar com altura e largura fixas — a barra de progresso dos troféus não deixa mais a linha mais alta que a dos saves
- **L1/R1 sem estranheza**: o ciclo Troféus→Saves→Nuvem do histórico é realinhado na abertura, no clique manual no menu lateral e na tecla/controle; R1 avança, L1 volta, com volta completa nos dois sentidos e sem pular aba depois de clicar numa aba (antes o clique cortava o avançar e o L1 voltava para a aba de antes do clique)

## v1.4.4
- **Cabeçalhos de Troféus e Saves idênticos**: mesmo molde literal nas duas abas — título, nota, busca, perfil, ordenação, **Restaurar todos** e **Atualizar** na mesma geometria. Saves ganhou busca, filtro de perfil, ordenação (nome/tamanho/slots) e Restaurar todos (backup mais recente de cada jogo, um por vez, com progresso e cancelar), igual aos Troféus
- **Imagens dos jogos nos Saves**: fontes de ícone ampliadas — appmeta/sce_sys interno, externo e USB com variantes `icon0_xx`, campo de ícone do `param.json`, `app.db`, meta do save por perfil, cache próprio e ícone do conjunto de troféus do mesmo título; placeholder só quando nada disso existe, com registro em `logs/icon-misses.log`
- Texto da aba Saves: **"Para restaurar seu Save, abra o jogo ao menos uma vez."**
- Barra lateral sem "(GPL-3.0)" no crédito (licença e crédito seguem no README/repositório e nas Configurações)
- Versão sem sufixo "-test": **v1.4.4**, arquivo `autosync_ps5_v1.4.4.elf`, notificação, painel, User-Agent e versão embutida para o payload manager

## v1.4.3 (em teste)
- **Textos curtos**: barra lateral e status sem detalhes — "63 jogos · sem mudança · 21:11", "Nuvem em dia · 21:11", saves idem; notas longas das abas removidas/encurtadas, botões e estados em uma frase curta
- **Saves com a mesma cara dos Troféus**: mesmo cartão/linha por jogo, **imagem do jogo/aplicativo** (ícone do appmeta/sce_sys via novo `/saves/icon`), selo PS5/PS4, resumo (slots · tamanho, perfil · código, backups · último), botões Criar/Restaurar na frente e acordeão de slots igual ao de troféus
- **Cabeçalho estável**: altura fixa nas três abas, **Atualizar** em posição e tamanho fixos, status/log em overlay sem empurrar o conteúdo, scrollbar estável — nada se move com poll, texto de status ou registro

## v1.4.2 (em teste)
- **Troféus sem duplicação**: removido o painel de detalhe da direita; cada jogo vira uma linha/cartão de largura total, igual aos Saves, com **Criar backup** e **Restaurar backup** na frente. Tocar no jogo expande a lista de conquistas logo abaixo dele (acordeão), com a apresentação nova (raridade, desbloqueado/bloqueado, data e contagem por raridade)
- **Correção: erro "Menu inicial: Cannot access uninitialized variable"** no registro — a linha de diagnóstico de entrada era usada antes de ser declarada na abertura do painel
- **Correção: horário do último backup em UTC** (ex.: 23:26 em vez de 20:26) — o resumo e o pop-up de backups agora formatam pela data real do arquivo na hora local do console, o painel redesenha ao sincronizar o relógio e o nome de backup manual só é gerado depois da sincronização
- Removida a linha de diagnóstico **Entrada:** do rodapé e das Configurações; fica só a dica limpa "Controle: L1/R1 abas"
- **Progresso de cópia de save legível**: abaixo de 1 MB mostra KB (antes ficava "0 MB" parado em save pequeno); acima, MB com uma casa decimal

## v1.4.1 (em teste)
- **Nome e versão também no payload manager**: o ELF agora carrega identificação embutida na seção `.comment` e como strings pesquisáveis (`Autosync PS5 v1.4.1-test`, `AUTOSYNC_PS5_VER:1.4.1`, autor Bilie e descrição), seguindo a convenção de versão embutida `NOME_VER:X.Y.Z` do PS5 Payload Manager (itsPLK). O nome do arquivo já segue o padrão `Nome_versao.elf` que o manager usa para exibir nome/versão e detectar atualizações: `autosync_ps5_v1.4.1-test.elf`

## v1.4 (em teste)
- **Correção: troféus parados no carregamento (v1.3.5)** — a carga inicial agora entra na fila em vez de ser descartada se outra operação estiver ocupando a tela (ex.: hash antigo de Restaurar restaurado pelo navegador), com progresso visível, timeout de 60 s/30 s e erro no registro/status, nunca travado em silêncio
- **Sem abas Criar/Restaurar**: cada jogo (Troféus e Saves) tem os botões **Criar backup** e **Restaurar backup** na frente dele; Restaurar abre um pop-up com todos os backups daquele jogo (data/tamanho, Restaurar/Apagar em cada um, confirmações curtas no mesmo padrão de diálogo). **Restaurar todos** virou botão no cabeçalho da aba Troféus
- **Troféus**: removido o campo "Buscar troféu" (inútil) e a lista de backups separada; cada jogo mostra resumo (progresso %, desbloqueados/total, quantidade de backups e data do último) e a lista de conquistas ganhou apresentação nova — cartões com ícone maior, cor da raridade (platina/ouro/prata/bronze) na borda e no selo, bloqueado esmaecido, data de desbloqueio e contagem por raridade no cabeçalho do jogo
- **Saves**: separação visual entre os jogos — cada jogo no seu cartão, com resumo de backups (quantidade e último) e os dois botões
- Mantidos: menu lateral Troféus/Saves/Nuvem por hash, L1/R1 pelo voltar/avançar nativo, cursor nativo sem roubo de foco, logo, status do backup automático, registro e diálogos curtos. L2/R2 saíram junto com as abas Criar/Restaurar

## v1.3.5 (em teste)
- **Desfeito o roubo de foco (cursor nativo restaurado)**: removidas todas as chamadas `focus()` de navegação, a navegação por foco com dpad/setas (gamepad e teclado), os contornos de foco e o foco ao abrir Configurações — era isso que fazia o dpad selecionar sem mover o mouse e o clique sair no lugar errado. Dpad, setas e cursor voltam a ser 100% do navegador do PS5, como antes. Só o botão seguro do diálogo de confirmação recebe foco, como originalmente
- Nome do arquivo do ELF agora leva a versão: `autosync_ps5_v1.3.5-test.elf` (o build gera o nome a partir da versão, daqui em diante)
- Mantidos os menus de links de hash da v1.3.4 e o L1/R1 pelo voltar/avançar nativo; L2/R2 (gamepad, wheel e teclado) agora ativam Criar/Restaurar **mudando o hash direto**, sem `focus()` e sem clique sintético

## v1.3.4 (em teste)
- **Menus refeitos do jeito pedido**: menu lateral e Criar/Restaurar (Troféus e Saves) agora são o **mesmo tipo de menu** — lista `<nav>` de links `<a href="#...">`, sem controle segmentado, sem tablist e sem `onclick`. Clicar num item muda o hash da página e a vista troca pelo `hashchange`: um caminho só para toque, controle e teclado
- **L1/R1 pelo voltar/avançar nativo do navegador**: como os menus são links de hash, voltar (L1) e avançar (R1) mudam o hash e o próprio navegador troca de aba. Removidas de vez a armadilha de histórico, a armadilha de rolagem (página de 300vh estacionada), os eventos de ponteiro sintéticos e a supressão de eco — era esse maquinário que reconhecia o L e cancelava a ação. Na abertura, o histórico é semeado com o ciclo das abas repetido e estacionado no meio, para voltar e avançar terem para onde ir nos dois sentidos
- **L2/R2, gamepad e teclado** ativam o item do menu focando o link e clicando nele, igual ao toque físico; a linha **Entrada:** mostra o item focado (ex.: "menu · foco em Saves · Restaurar backup (#saves-restaurar)")

## v1.3.3 (em teste)
- **Logo novo aprovado** (troféu dourado, nuvem, setas de sincronização e o nome Autosync): substitui o logo anterior em tudo — ícone da notificação e do atalho na tela inicial do PS5, barra lateral e favicon do painel, README, site e GUI do Windows. Na primeira ativação o atalho é reinstalado sozinho para o ícone novo aparecer

## v1.3.2 (em teste)
- Controle: **L1/L2 refeitos pelo mesmo método do menu lateral** — um caminho único de navegação (`goTab`/`goMode`) para menu lateral, botões Criar/Restaurar e L1/R1/L2/R2; o L foca o botão do menu lateral, dispara os eventos de ponteiro nele e chama a mesma função do toque, conferindo a troca e forçando se não trocar. A linha **Entrada:** agora mostra antes → depois (ex.: "L1 (voltar) · Troféus → Nuvem ✓")
- Causa do "reconhece mas não faz nada": o evento de recentralização da armadilha (popstate do histórico no L1, rolagem de estacionar no L2) escapava da supressão antiga e era lido como R1/R2, cancelando a troca do L na hora — os R não sofriam porque o cancelamento caía na mesma direção. Supressão agora é por janela de tempo, com trava anti-cancelamento para o eco

## v1.3.1 (em teste)
- Painel: removido o botão **Atualizar** duplicado da aba Troféus (ficou só o da linha Criar/Restaurar, igual a Saves; Nuvem não tinha duplicado)
- Controle: **L1/R1 e L2/R2 agora disparam o mesmo clique** dos botões do menu lateral e de Criar/Restaurar. Corrigido o "reconhece mas não faz nada": com as Configurações abertas a troca era bloqueada em silêncio; agora ela fecha as Configurações e troca, e a linha **Entrada:** confirma o clique ("clicou em Saves")
- **Logo novo do Autosync PS5** (troféu dourado, nuvem e setas de sincronização): aparece no próprio PS5 — ícone da notificação ao ativar, ícone do atalho na tela inicial e favicon do painel — além da barra lateral do painel, do README, do site e da GUI do Windows. Na primeira ativação desta versão o atalho é reinstalado sozinho para o ícone novo aparecer

## v1.3 (em teste)
- **Novo nome: Autosync PS5** (antes Autosync Trophies) — agora o programa cuida de troféus e saves, então o nome antigo não representava mais tudo. Painel, notificações, ELF (`autosync_ps5.elf`), documentação e pacote Windows renomeados
- Compatibilidade mantida: pastas internas do console e pastas do Google Drive (`PS5-Trophy-Backups` e `PS5-Save-Backups`) não mudaram, backups e login existentes continuam valendo sem fazer nada

## v1.2.6 (em teste)
- Controle: corrigidos os botões **L1/L2**, que não respondiam no navegador do PS5 (os R já funcionavam). L1: armadilha de histórico com várias sentinelas dos dois lados e recentralização por `pushState` — antes, voltar consumia a única entrada e o próximo L1 saía da armadilha, principalmente com diálogo aberto. L2: a janela agora fica estacionada no meio de uma área de rolagem com espaço para cima e para baixo, então rolar para cima gera evento mesmo com a lista já no topo (antes o PageUp no topo não chegava à página)
- Diagnóstico **Entrada:** agora registra a direção detectada (L1 voltar/aba anterior, R1 avançar/próxima aba, L2 rolar para cima/Criar backup, R2 rolar para baixo/Restaurar backup)

## v1.2.5 (em teste)
- **Backup automático de saves ao ativar**, como os troféus: verifica todos os jogos/perfis pelo hash dos arquivos internos, só cria e envia para a pasta `PS5-Save-Backups` o que mudou desde a última rodada, nunca apaga nada e pula jogo em execução. Roda depois do backup automático de troféus, com status e contagens próprios na aba Saves; envio que falhou ou ficou sem conta é tentado de novo na próxima ativação, sem duplicar zip
- **Restaurar save: requisito documentado** — para restaurar, abra o jogo uma vez e gere um save antes. Restaurar sem nenhum save do jogo no console (formatação/console novo) não é reconhecido pelo jogo, como provado em teste real; o painel avisa isso no cabeçalho da aba Saves, na confirmação de restauração e no status, sem alterar nada
- Controle no navegador do PS5: L1/R1 são voltar/avançar do próprio navegador, então o painel usa o histórico da página para transformar voltar/avançar em troca de aba; L2/R2 chegam como rolar página (PageUp/PageDown) e trocam Criar/Restaurar. A linha **Entrada:** de diagnóstico agora fica no topo das Configurações e também no rodapé, sempre visível, mostrando a última tecla/botão que o navegador entregou

## v1.2.4 (em teste)
- Saves: restaurar do zero — metadados PS5PARAM agora gravados/lidos pela rota nativa do sistema (`/dev/pfsctldev`, como o garlic-savemgr atual), com a função de biblioteca só como último recurso; corrigido também um erro nosso que escrevia no campo `fs_ext` do cabeçalho autenticado da imagem, o que fazia o kernel recusar a gravação (`0x8002002d`) e nada era instalado. Se falhar, o registro mostra cada tentativa (dispositivo, comando e código)
- Painel: anti-cache reforçado (cabeçalhos no-cache + conferência de versão com recarga automática `?v=`), para o navegador do PS5 não mostrar painel antigo com horário errado/NaN depois de atualizar o ELF

## v1.2.3 (em teste)
- Diálogos só com confirmação curta (ex.: "Restaurar Wonderboy?"), sem nome de arquivo, perfil ou explicações longas; os detalhes vão para o registro
- Controle: novas rotas para L1/R1 e L2/R2 no navegador do PS5 (gamepad em qualquer mapeamento, gatilhos como eixo, teclas PageUp/PageDown/Home/End e outras, setas para navegar pelo foco); Configurações mostra a última entrada detectada para diagnóstico
- Registro: corrigidos o horário em UTC e o "NaN:NaN:NaN" da primeira linha (relógio do console sincronizado antes de imprimir, com fila e validação)

## v1.2.2 (em teste)
- Saves: correção do restaurar sem save/slot existente — o `param.sfo` real do PS5 (metadados PS5PARAM no cabeçalho da imagem) agora entra no backup e é gravado e conferido na imagem do slot criado, antes de instalar; sem isso o jogo ignorava o slot criado mesmo com a restauração dizendo sucesso
- Saves: diagnóstico por fases no registro e na linha de status (criando imagem, montando, gravando arquivos, fechando/re-selando, verificando, PS5PARAM gravado/conferido, instalando, registrando no savedata.db); se os metadados reais falharem ou o backup for antigo, o aviso aparece explicitamente, sem sucesso silencioso
- **Backups antigos de save devem ser refeitos** com a v1.2.2 ou mais nova para restaurar depois de formatar/trocar de console (os antigos não têm os metadados reais; em slot existente eles continuam restaurando)
- Painel padronizado: Troféus e Saves com o mesmo controle Criar backup/Restaurar backup no topo (com contagens), mesmo layout de cartões, botão Apagar em cada backup de troféu (console e pasta `PS5-Trophy-Backups` do Drive, com confirmação; o backup original só apaga com confirmação nomeando o ORIGINAL), pergunta manter/apagar anteriores ao criar backup de troféu (aplicada depois do envio, original e automático sempre mantidos) e mesma linha de fase ao vivo acima do registro
- Todos os diálogos do painel no mesmo padrão visual (mesmo cartão, título, texto e botões, foco no botão seguro), sem diálogos nativos do navegador
- Cabeçalho fixo em cada aba (título, Criar/Restaurar e busca/ações sempre visíveis; só a lista rola por baixo), no computador, na TV e no celular
- Controle: L1/R1 trocam as abas Troféus/Saves/Nuvem e L2/R2 trocam Criar/Restaurar na tela atual (teclado: `[` `]` e `;` `'` ou `,` `.`)

## v1.2.1 (em teste)
- Saves: botão Apagar em cada backup (apaga do console e da pasta `PS5-Save-Backups` do Google Drive, com confirmação; backup de segurança só apaga nomeado na confirmação)
- Saves: ao criar backup de jogo que já tem anteriores, pergunta se mantém os anteriores ou apaga e mantém só o novo — a limpeza só acontece depois que o novo sobe para o Drive, e backups de segurança são mantidos

## v1.2 (em teste)
- Saves: restaurar sem save/slot existente, sem abrir o jogo antes (cria a imagem do slot e registra no sistema) — cenário de formatação/troca de console
- Correção do horário do registro do painel (fuso do console)

## v1.1 (em teste)
- **Saves dos jogos** no mesmo ELF, sempre separados dos troféus: aba própria, pasta `PS5-Save-Backups` no Google Drive, contagens e registros separados
- Backup portátil de save (exporta os arquivos internos), pensado para formatação/troca de console/conta, com re-assinatura na restauração e backup de segurança antes de restaurar
- Botões Criar backup / Restaurar backup no topo da aba Saves
- Nome real dos jogos na lista de saves; snapshots internos do sistema (`sce_bu`) ignorados
- Progresso vivo com fase, porcentagem e tempo decorrido; tela não congela mais ao concluir

## v1.0.1
- Textos naturais sem "(s)", Configurações embaixo da linha da nuvem
- Tema Azul infinito padrão + seletor de temas (Ameixa noturna, Azul infinito, Grafite quente)
- Crédito "criado por Bilie", baseado no Trophy Manager de TMGHD272 (GPL-3.0)

## v1.0
- Backup automático de troféus ao ativar, só do que mudou
- Google Drive por QR code, zero configuração, pasta `PS5-Trophy-Backups`
- Restaurar todos os troféus (mais recente de cada jogo)
- Painel em português brasileiro, sem nenhuma função de editar troféus
- Funciona com DNS de jailbreak que bloqueia `*.googleapis.com` (DNS-over-HTTPS)
