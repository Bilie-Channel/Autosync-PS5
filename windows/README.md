# Autosync Trophies para Windows (opcional)

Companheiro para PC: mantém uma cópia dos backups de troféus no computador,
sincronizada com o Google Drive e o OneDrive.

- Baixa os backups novos do PS5 pelo painel do payload (porta 2727) para
  `Documentos\TrophyBackups`, no mesmo formato `.zip` do aplicativo
  original.
- Mantém essa pasta sincronizada com `PS5-Trophy-Backups` no Google Drive
  e no OneDrive deste PC: backup novo em qualquer lugar aparece nos outros,
  sem apagar nada (conflitos são guardados numa pasta `Conflitos`).
- Roda sozinho a cada 5 minutos e ao entrar no Windows.
- Tem janela própria (GUI), sem janela de cmd: estado do PS5, Google
  Drive, OneDrive e do automático, sincronizar agora, testar conexão e
  temas de cores.

## Como usar

1. Extraia os arquivos numa pasta sua (por exemplo `D:\PS5\PS5-Trophy-Sync`).
2. Rode `INSTALAR.bat` uma vez e informe o IP do PS5 quando pedir
   (Enter pula: sincroniza só as pastas do PC).
3. Abra a janela pelo `GUI.vbs`.

Para remover a tarefa automática, rode `DESINSTALAR.bat`. Detalhes no
`LEIA-ME.txt`.

Usa os clientes já logados do Google Drive para computador e do OneDrive:
nenhuma senha ou token é pedido.
