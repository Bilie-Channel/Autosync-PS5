# Como publicar o Autosync PS5 v1.4.9 no GitHub

Passo a passo para atualizar o repositório existente
(`Bilie-Channel/Autosync-Trophies`) e publicar a release v1.4.9.

## 1. Renomear o repositório

1. Abra o repositório no GitHub → **Settings**.
2. Em **Repository name**, troque para `Autosync-PS5` e clique em
   **Rename**. O endereço antigo redireciona sozinho.
3. O site passa a ser `https://bilie-channel.github.io/autosync-ps5/`
   (privacidade em `.../privacidade.html`). Depois, no Google Cloud
   Console → Tela de consentimento OAuth → Branding, troque o nome do app
   para **Autosync PS5** e atualize as URLs para esse endereço.

## 2. Enviar os arquivos atualizados

1. Extraia o `autosync-ps5-repositorio.zip` numa pasta.
2. No repositório, **Add file → Upload files**.
3. Arraste **o conteúdo** da pasta extraída (não a pasta em si) — README,
   CHANGELOG, LICENSE, RELEASE-v1.4.9.md, PUBLICAR-NO-GITHUB.md,
   .gitignore, o `banner.png`, o `logo.png` e as pastas `payload` e `docs`.
   **Não** vai nenhum `.elf` nem `.zip` no código: eles vão na Release.
4. Em "Commit changes", escreva `Autosync PS5 v1.4.9` e confirme.
   Arquivos com o mesmo nome são substituídos.
5. Se as pastas `windows` ou `assets` ainda existirem no repositório no
   GitHub, apague elas por lá (abrir a pasta → `...` → **Delete
   directory** → commit): o upload não apaga arquivos antigos sozinho. O
   logo agora é o `logo.png` na raiz do repositório.

> Se o arrastar-e-soltar não levar as pastas, envie em partes ou use o
> GitHub Desktop: clone o repositório, copie o conteúdo para dentro,
> commit e push. Apague do repositório arquivos antigos que não existam
> mais no pacote, se houver.

## 3. Conferir o site

1. **Settings → Pages**: Source **Deploy from a branch**, branch **main**,
   pasta **/docs** (já deve estar assim).
2. Abra `https://bilie-channel.github.io/autosync-ps5/` e confira o banner e o logo novos.

## 4. Criar a Release v1.4.9

1. Na página do repositório, **Releases → Draft a new release**.
2. **Tag**: digite `v1.4.9` e escolha criar a tag nova.
3. **Título**: `Autosync PS5 v1.4.9`.
4. **Descrição**: cole o conteúdo inteiro de `RELEASE-v1.4.9.md`.
5. **Anexo**: arraste para a área de anexos o arquivo
   `autosync_ps5_v1.4.9.elf`.
6. **Publish release**.

## Pronto

Confira a página do repositório (README com banner e logo), a release com o
anexo baixando e o site no ar. Para divulgar, passe o link do repositório.
