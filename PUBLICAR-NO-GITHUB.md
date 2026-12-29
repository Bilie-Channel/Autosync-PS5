# Como publicar o Autosync Trophies no GitHub

Passo a passo único. Depois disso, cada versão nova é só repetir o passo 4.

## 1. Criar o repositório

1. Entre em [github.com/new](https://github.com/new).
2. Nome: **autosync-trophies**. Visibilidade: **Public**.
3. Não marque nenhuma opção de inicialização (sem README, sem .gitignore,
   sem licença — já vão os nossos). Clique em **Create repository**.

## 2. Enviar os arquivos

1. Extraia o zip `autosync-trophies-repositorio.zip` numa pasta.
2. Na página do repositório vazio, clique em
   **uploading an existing file**.
3. Arraste **o conteúdo** da pasta `autosync-trophies-repo` (não a pasta em
   si), **menos o `autosync_trophies.elf`** — ele vai na Release, não no
   código. As pastas `payload`, `docs` e `windows` vão junto com tudo
   dentro.
4. Em "Commit changes", escreva `Autosync Trophies v1.0.1` e confirme.

> Se o arrastar-e-soltar não levar as pastas, envie em partes: primeiro os
> arquivos soltos, depois entre em cada pasta criada e envie o conteúdo
> dela. Ou use o GitHub Desktop: clone o repositório, copie o conteúdo
> para dentro (sem o ELF), commit e push.

## 3. Publicar o site (página inicial + privacidade)

1. No repositório, **Settings → Pages**.
2. Em *Source*: **Deploy from a branch**. Branch: **main**, pasta:
   **/docs**. Salve.
3. Em um ou dois minutos o site estará em
   `https://SEUUSUARIO.github.io/autosync-trophies/`, com a privacidade em
   `.../privacidade.html`. São esses endereços que vão no cadastro do
   Google (Branding), se ainda não estiverem lá.

## 4. Criar a Release v1.0.1

1. Na página do repositório, clique em **Releases** (lado direito) →
   **Create a new release**.
2. Tag: **v1.0.1** (crie a tag nova ao digitar). Título:
   **Autosync Trophies v1.0.1**.
3. Cole o conteúdo de `RELEASE-v1.0.1.md` na descrição.
4. Arraste o **`autosync_trophies.elf`** (o que ficou de fora do passo 2)
   para a área de anexos.
5. **Publish release**.

## Pronto

A página do repositório mostrará o README com as instruções, a Release
terá o ELF para baixar e o site estará no ar. Para divulgar, é só passar o
link do repositório.
