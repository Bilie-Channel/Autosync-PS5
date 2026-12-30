# Compilando o payload

O `autosync_ps5_v1.4.7.elf` é compilado a partir de `main.c` e dos cabeçalhos
desta pasta (`autobackup.h`, `cloud.h`, `cloudlogin.h`, `cloudupload.h`,
`webpanel.h`, `savebackup.h`, `icon_data.h`), com o painel web em `web/page.html`.

## O que você precisa

- **ps5-payload-sdk** (ps5-payload-dev/sdk) — testado com a v0.50.
- **pacbrew** extraído no prefixo homebrew do SDK
  (`$SDK/target/user/homebrew`), com **libcurl** (testado 8.18.0),
  **OpenSSL** (3.5.2), libpsl, zlib e zstd, além do pacote de certificados
  `etc/ca-bundle.crt`.
- **Node/npm** (só para baixar o fonte do SQLite via `better-sqlite3`,
  igual ao build original) e **Python 3**.

## Como compilar

```sh
cd payload
PS5_PAYLOAD_SDK=/caminho/do/ps5-payload-sdk ./build_cloud.sh
```

O script:

1. gera `ca_bundle.h` a partir do `ca-bundle.crt` do pacbrew (certificados
   embutidos de reserva; no console ele prefere a lista de CAs do sistema);
2. compila o SQLite em `build/libsqlite3.a` (reaproveita se já existir);
3. gera `webpage.h` a partir de `web/page.html` (via `web/make.py`);
4. compila e linka com libcurl/OpenSSL e gera `autosync_ps5_v<versão>.elf`
   nesta pasta, já com strip.

`ca_bundle.h`, `webpage.h` e a pasta `build/` são gerados — não precisam
estar no repositório.

## Observação sobre o cliente OAuth do Google

Os identificadores do aplicativo Google (cliente do tipo TV/dispositivo
limitado) estão em `cloudlogin.h` e vão embutidos no ELF, para o usuário
final só escanear o QR e aprovar a própria conta, sem configurar nada.
Quem compilar uma versão própria pode registrar o seu aplicativo no Google
Cloud (API do Drive ativada, cliente "TVs e dispositivos de entrada
limitada", escopo `drive.file`) e trocar as constantes — ou usar a
configuração avançada do painel, sem recompilar.


> O ID e o segredo do cliente Google não vão no código-fonte público: em `cloudlogin.h`, troque `COLE_O_ID_DO_SEU_CLIENTE_GOOGLE` e `COLE_O_SEGREDO_DO_SEU_CLIENTE_GOOGLE` pelos dados do seu cliente (tipo TVs/dispositivos de entrada limitada) antes de compilar. O ELF oficial da release já vem com o cliente do projeto embutido.
