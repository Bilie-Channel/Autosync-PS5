<p align="center">
  <img src="banner.png" alt="Autosync PS5" width="100%">
</p>
<h1>Autosync PS5</h1>
<p><strong>Backup automático dos troféus e dos saves do seu PS5, sincronizado com o Google Drive.</strong></p>
<table>
  <tr>
    <td>
      <p>Ao ativar o Autosync PS5 no console, ele faz backup de todos os jogos que mudaram e envia os backups novos para a sua própria conta do Google Drive, sem duplicar e sem apagar nada.</p>
      <p><strong>Coloque o ELF no autoloader</strong> do seu desbloqueio: assim ele sincroniza sozinho a cada desbloqueio, sem abrir nada. O painel só é necessário na primeira conexão pelo QR code e quando você quiser restaurar um backup.</p>
      <p>A conexão com a conta é feita uma única vez, escaneando um QR code com o celular e aprovando o acesso. No Google Drive, o aplicativo acessa apenas os arquivos que ele mesmo cria.</p>
    </td>
  </tr>
</table>
<p><a href="https://bilie-channel.github.io/Autosync-PS5/privacidade.html">Política de Privacidade</a></p>
<p>Autosync PS5 v1.4.9 — criado por Bilie, baseado no Trophy Manager de TMGHD272.</p>

Troféus e saves ficam sempre separados: pastas, abas e contagens próprias.
É um programa só de backup e restauração: não desbloqueia, não zera e
não edita troféu nenhum.
Recursos
Backup automático de troféus — ao ativar o payload e a cada
  5 minutos com ele ativo. Desbloqueou uma conquista jogando, o backup novo
  é criado e enviado sozinho, sem reiniciar.
Backup automático de saves — ao ativar o payload, verifica todos os
  jogos e perfis e só cria backup do que mudou. Jogo em execução é pulado.
Google Drive por QR code — conecte uma única vez escaneando o QR com
  o celular e aprovando na sua conta. Sem digitar senha no console e sem
  configurar nada.
Envio automático — backups novos sobem para as pastas
  PS5-Trophy-Backups (troféus) e PS5-Save-Backups (saves) do seu Drive.
  Nada é apagado nem sobrescrito na nuvem.
Criar e restaurar por jogo — cada jogo tem os botões
  Criar backup e Restaurar backup; restaurar abre a lista de
  backups daquele jogo.
Restaurar todos — restaura o backup mais recente de cada jogo em
  sequência, com progresso e cancelar. Feito para console novo ou formatado.
Save portátil — backup pensado para formatação e troca de console,
  com backup de segurança antes de restaurar.
Painel em português brasileiro — abas Troféus, Saves e Nuvem, com
  imagem e nome reais dos jogos, busca, filtro de perfil e ordenação.
  L1/R1 trocam de aba no controle.
Temas do painel — Azul infinito, Ameixa noturna e Grafite quente.
Requisitos
PS5 com jailbreak e um carregador de payloads (payload loader ou
  autoloader).
Uma conta Google com Google Drive.
Celular na mesma rede, só para aprovar a primeira conexão pelo QR code.
Instalação
Baixe o autosync_ps5_v1.4.9.elf na página de Releases deste
   repositório.
Coloque o ELF no autoloader do seu desbloqueio. Assim ele
   sincroniza sozinho a cada desbloqueio, sem abrir nada.
Na primeira ativação, abra o painel pelo atalho na tela inicial do PS5
   ou pelo endereço mostrado na notificação.
Vá na aba Nuvem, escaneie o QR code com o celular e aprove o
   acesso na sua conta Google.
Pronto. Daí em diante, troféus e saves que mudarem sobem sozinhos para
   o seu Drive. O painel só é necessário para restaurar um backup ou criar
   um backup manual.
Como funciona
Ao ativar, o Autosync PS5 verifica troféus e saves de todos os jogos e
  perfis. Só o que mudou desde a última vez vira backup novo e é enviado.
Com o payload ativo, os troféus continuam sendo verificados a cada
  5 minutos, então uma conquista desbloqueada durante o jogo também é
  salva sem precisar reiniciar.
Se nada mudou, nada é criado nem enviado: a linha da nuvem mostrando
  "0 enviados" significa apenas que está tudo em dia.
Alguns setups de DNS de jailbreak bloqueiam os domínios do Google
  (*.googleapis.com). O Autosync PS5 contorna isso resolvendo esses
  domínios via DNS-over-HTTPS, com o certificado validado normalmente.
  Você não precisa mudar nada na rede.
Restaurar um save
Para restaurar seu Save, abra o jogo ao menos uma vez.
Depois de formatar ou trocar de console, abra o jogo uma vez e gere um
save antes de restaurar. Sem nenhum save do jogo no console, o jogo não
reconhece o save restaurado — por isso esse passo é obrigatório.
Antes de restaurar, o Autosync PS5 faz um backup de segurança do estado
atual, para você poder voltar atrás.
Privacidade
No Google Drive, o aplicativo usa o escopo drive.file: ele só
  enxerga e gerencia os arquivos e as pastas que ele mesmo cria. Não lê,
  não altera e não apaga nenhum outro arquivo da sua conta.
Os backups ficam na sua conta do Drive e os tokens de acesso ficam
  guardados somente no seu console.
Não existe servidor do Autosync PS5: o desenvolvedor não recebe, não
  armazena e não tem acesso a nenhum dado seu.
Você pode desconectar a conta a qualquer momento na aba Nuvem e revogar
  o acesso nas configurações de segurança da sua conta Google.
Veja a Política de Privacidade.
Perguntas frequentes
Preciso abrir o painel para sincronizar?
Não. Com o ELF no autoloader, a sincronização acontece sozinha a cada
desbloqueio. O painel é só para a primeira conexão pelo QR code,
restaurações e backups manuais.
A linha da nuvem diz "0 enviados". Deu erro?
Não: significa que nada mudou desde a última sincronização. Só sobe backup
novo.
Formatei o console. Como restauro tudo?
Conecte o Google de novo pelo QR code, abra cada jogo uma vez para gerar
um save e use o Restaurar todos nas abas Troféus e Saves.
Ele edita ou desbloqueia troféus?
Não. As funções de edição do projeto original foram removidas, inclusive
por dentro: só backup e restauração.
Os backups são compatíveis com o Trophy Manager original?
Sim, mesmo formato e mesma pasta no console.
Compilar
O código-fonte do payload está na pasta payload/. Veja
payload/README-compilar.md para as instruções de compilação.
Créditos e licença
Autosync PS5, criado por Bilie, é um fork do
PS5 Trophy Manager de
TMGHD272: a leitura de troféus, o backup e a restauração vêm do projeto
original. Por cima foram adicionados o backup automático, o backup de
saves, o login por QR e o envio ao Google Drive, o Restaurar todos, a
remoção das funções de edição, o painel em português e o visual novo.
Distribuído sob a licença GPL-3.0 (arquivo LICENSE), como o projeto
original.
Aviso
Use por sua conta e risco. Jailbreak sempre envolve risco, inclusive de
banimento da PSN, como já avisado no projeto original. Troféus já
sincronizados com a PSN não são alterados por backup/restauração.
Faça um primeiro backup completo e confira as pastas no Drive antes de
confiar a recuperação a ele.
