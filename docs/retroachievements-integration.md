# Integração com RetroAchievements

Este documento descreve a integração existente neste projeto e como adaptar sua arquitetura para outro jogo ou emulador. O cliente é implementado em C++ e usa **rcheevos**, uma biblioteca C que encapsula a API e o runtime de conquistas do RetroAchievements.

> O código deste projeto não define uma classe C++ chamada `RetroAchievements`. A integração é organizada como um módulo (`rt::ra`) com estado interno, funções públicas e callbacks C passados ao `rc_client`. Abaixo, “componentes” e “responsabilidades” descrevem esse desenho sem pressupor classes que não existem.

## Visão geral

O fluxo básico é:

1. O aplicativo cria o `rc_client` e fornece uma função para ler a memória do jogo e outra para transportar as requisições HTTP.
2. A imagem/disco do jogo é identificada pelo hash esperado pelo RetroAchievements.
3. O usuário autentica e o cliente carrega o conjunto de conquistas associado ao hash.
4. A cada quadro, o runtime avalia os gatilhos usando a memória atual do jogo.
5. Os eventos do cliente atualizam a interface e, quando necessário, o `rc_client` envia desbloqueios e resultados ao serviço.

Neste projeto o modo é **softcore**: save states, cheats e opções do port continuam disponíveis. Conquistas não oficiais estão desativadas.

```text
Interface / menu
       │ login, status, lista de conquistas
       ▼
rt::ra (achievements.cpp) ───────► rc_client (rcheevos)
       │                                  │
       │ callbacks HTTP                   │ pede memória / emite eventos
       ▼                                  ▼
 fila HTTP / http::fetch             readMemory → memória do jogo
       │
       ▼
retroachievements.org / media.retroachievements.org
```

## Componentes no projeto

| Componente | Arquivo | Responsabilidade |
|---|---|---|
| Fachada e estado do cliente | [`src/runtime/achievements.h`](../src/runtime/achievements.h), [`src/runtime/achievements.cpp`](../src/runtime/achievements.cpp) | Inicializar, autenticar, carregar o jogo, avançar o runtime, consultar status/lista e guardar progresso dos save states. |
| Transporte HTTP multiplataforma | [`src/runtime/http.h`](../src/runtime/http.h), [`src/runtime/http.cpp`](../src/runtime/http.cpp) | Executar GET/POST e downloads fora da thread de emulação, usando o backend da plataforma. |
| Login local pelo navegador | [`src/runtime/ra_web_login.cpp`](../src/runtime/ra_web_login.cpp) | Servir um formulário em loopback, encaminhar credenciais ao módulo principal e exibir o resultado. Não é necessário se o outro projeto tiver outro fluxo de login. |
| Interface | [`src/runtime/gfx/menu.cpp`](../src/runtime/gfx/menu.cpp) | Controles de login, status, opções, progresso e lista visual. É específica deste aplicativo. |
| Persistência de opções | [`src/runtime/settings.h`](../src/runtime/settings.h), [`src/runtime/settings.cpp`](../src/runtime/settings.cpp) | Guardar opção de ativação, usuário, token e preferências de notificações/Encore. |
| Biblioteca | [`extern/rcheevos`](../extern/rcheevos) | Implementação do protocolo, hashing, runtime de conquistas e estruturas da API. Compilada como biblioteca estática `rcheevos` no CMake. |

## Responsabilidades do módulo `rt::ra`

O cabeçalho [`achievements.h`](../src/runtime/achievements.h) é a API interna entre a emulação e a interface. Seus principais grupos de funções são:

### Ciclo de vida e execução

- `init(discPath)`: guarda o caminho do disco, cria o cliente e, se a integração estiver ligada, começa hash e login.
- `setDisc(discPath)`: informa a imagem escolhida depois da inicialização do launcher.
- `frame()`: entrega respostas HTTP pendentes, recolhe login do navegador, avança `rc_client_do_frame` se o jogo foi carregado; caso contrário chama `rc_client_idle`.
- `idle()`: faz o processamento assíncrono enquanto o launcher está aberto, sem avaliar um quadro do jogo.
- `setEnabled(on)`: ativa hash/login ou descarrega o jogo quando desativado.

O loop da emulação chama `ra::frame()` uma vez por retrace em [`hw.cpp`](../src/runtime/hw/hw.cpp). O launcher chama `ra::idle()` enquanto o jogo não está em execução. Essa separação mantém o `rc_client` no thread proprietário do estado do jogo.

### Autenticação

- `login(user, password)`: chama `rc_client_begin_login_with_password`.
- `startLogin()` (interno): tenta autenticar com usuário e token guardados por `rc_client_begin_login_with_token`.
- `importDolphinLogin(...)`: procura `RetroAchievements.ini` nas pastas de configuração do Dolphin e reutiliza `Username` e `ApiToken`.
- `logout()`: descarrega o jogo, encerra a sessão do cliente e apaga o token persistido.
- `onLogin(...)` (callback): trata sucesso/erro, persiste o token renovado retornado pelo cliente, atualiza mensagem/status e inicia o carregamento do conjunto quando possível.

Senha e token têm papéis diferentes. A senha só é usada para a solicitação de login. O token retornado é usado para sessões posteriores. Neste projeto, usuário e token são salvos nas configurações locais; quem portar deve escolher armazenamento compatível com sua plataforma e proteger o token conforme o modelo de segurança do aplicativo.

### Identificação e carregamento do jogo

- `computeHash()` usa `rc_hash_generate` com `RC_CONSOLE_GAMECUBE` e callbacks de leitura do disco.
- Os callbacks `discOpen`, `discSeek`, `discTell`, `discReadFn` e `discClose` adaptam o leitor de imagens do projeto ao `rc_hash`.
- O hash é calculado em um thread de trabalho; `startGame()` espera até que hash e autenticação estejam prontos.
- `rc_client_begin_load_game(hash, onGameLoaded, ...)` pede o conjunto. `onGameLoaded` reporta jogo desconhecido ou falha e obtém título, resumo e ícone quando disponível.

Outro projeto deve usar o método de hash apropriado à plataforma/console e ao formato de mídia. Não copie `RC_CONSOLE_GAMECUBE` nem os callbacks de disco sem adaptar: o hash e o mapeamento de memória precisam corresponder ao jogo reconhecido pelo serviço.

### Memória do jogo

`readMemory(addr, buf, n, client)` é o adaptador entre o endereço que os gatilhos do RetroAchievements esperam e a memória do emulador. O projeto mapeia endereços de MEM1 para a memória guest a partir de `0x80000000`, limita a leitura ao tamanho da região e copia bytes na ordem armazenada.

Este é o principal ponto específico do emulador. Para portar:

1. Identifique as regiões que o console/runtime do RetroAchievements expõe.
2. Traduza endereços do runtime para buffers guest válidos.
3. Respeite limites, endianness e semântica de leitura esperados pela biblioteca.
4. Faça a leitura apenas em um thread/estado consistente com o loop do emulador.

Uma tradução errada pode fazer o jogo carregar normalmente, mas impedir que os gatilhos e o Rich Presence reflitam o estado real.

### Transporte HTTP assíncrono

`rc_client_create(readMemory, serverCall)` recebe `serverCall` como callback para solicitações geradas pelo `rc_client`. `serverCall` copia URL, corpo POST e content type para um trabalho na fila da API. Um worker chama `http::fetch`; a resposta é colocada numa fila de respostas. No thread do jogo, `frame()`/`idle()` invoca o callback de resposta fornecido pelo `rc_client` com `rc_api_server_response_t`.

Esse arranjo é importante: as operações de rede podem bloquear, então não devem ocorrer no caminho crítico de leitura de memória e avaliação de cada quadro. Falhas sem resposta são marcadas como erro de cliente repetível para permitir as tentativas do `rcheevos`. Erros HTTP recebidos são repassados com seu status e corpo.

O adaptador HTTP do projeto usa:

- Windows: WinHTTP;
- Linux: libcurl carregada em runtime;
- Android: `HttpURLConnection` via JNI;
- PS5: libSceHttp.

Um port pode implementar somente o backend da plataforma alvo, desde que preserve GET/POST, HTTPS, corpo/status da resposta, user agent e execução fora do thread de emulação. Downloads de imagens usam uma fila independente para não atrasar requisições de conquistas.

### Eventos, status e apresentação

`onEvent(...)` recebe eventos do cliente. O projeto trata desbloqueio de conquista, início/falha/submissão de leaderboard, conclusão do conjunto, erros do servidor e desconexão/reconexão. O callback deve ser curto e não bloquear; aqui ele registra eventos e agenda pop-ups.

As funções de consulta expõem dados já preparados para a interface:

- `status()`: ativação, login, jogo carregado, resumo de pontos/conquistas e última mensagem;
- `achievements()`: lista de conquistas core, ordenada pelo agrupamento do `rc_client`, com título, descrição, pontos, estado, progresso medido e URL do distintivo;
- `image(url)`: solicita/recupera o distintivo e converte PNG em textura no thread gráfico;
- `popups()`: eventos temporários para o overlay;
- `richPresenceArea()`: extrai a área da mensagem de Rich Presence para uso pelo status de jogo/Discord.

Essas funções são conveniências da interface, não requisitos do protocolo. Um projeto sem UI pode removê-las e consumir diretamente eventos/status do `rc_client`.

### Save states

`saveState()` serializa o progresso parcial do `rc_client` com `rc_client_serialize_progress_sized`, dentro de uma seção própria do save state. `loadState()` restaura o blob em `afterLoad()` usando `rc_client_deserialize_progress_sized`. Isso preserva medidas/parciais ao restaurar um save state; não substitui o estado de desbloqueio mantido no servidor.

Ao portar, inclua os dados serializados no formato versionado do save state e restaure somente depois que o jogo/conjunto estiver carregado. Defina explicitamente o comportamento quando o blob estiver ausente ou pertencer a outra sessão.

## Sequência de integração sugerida

1. **Adicionar rcheevos ao build.** Este projeto compila fontes de `extern/rcheevos` como biblioteca estática, exporta `extern/rcheevos/include` e define `RC_CLIENT_SUPPORTS_HASH`.
2. **Implementar `readMemory`.** Faça o mapeamento de endereços e buffers do console correto.
3. **Implementar o transporte.** Forneça `rc_client` um callback que execute HTTP em worker e devolva respostas no thread dono do cliente.
4. **Criar/configurar o cliente.** Instale callback de eventos e log, configure hardcore/unofficial conforme produto e construa um user agent identificável. Neste port: hardcore `0`, unofficial `0`.
5. **Identificar a mídia.** Calcule o hash correto sem bloquear o loop principal.
6. **Autenticar.** Carregue token existente ou faça login e persista o token retornado. Nunca grave a senha em logs/configuração.
7. **Carregar o jogo.** Aguarde hash e login, chame `rc_client_begin_load_game` e trate jogo desconhecido/falha.
8. **Avançar o runtime.** Chame `rc_client_do_frame` no ponto estável do ciclo de emulação; durante pausas/launcher, chame `rc_client_idle` para processar callbacks/respostas.
9. **Consumir eventos e expor estado.** Mostre progresso e erros relevantes; baixe imagens separadamente.
10. **Integrar save states e desligamento.** Serialize progresso, descarregue jogo, pare workers e feche recursos conforme o ciclo de vida do aplicativo.

## Interface mínima recomendada para outro projeto

Uma fachada equivalente pode manter API simples, sem expor detalhes da UI:

```cpp
class Achievements {
public:
    bool initialize(const EmulatorMemory& memory, HttpTransport& http);
    void setDisc(const DiscImage& disc);
    void loginWithToken(std::string_view user, std::string_view token);
    void loginWithPassword(std::string_view user, std::string_view password);
    void frame();
    void idle();
    Status status() const;
    std::vector<Achievement> list() const;
    std::vector<std::byte> saveProgress() const;
    void loadProgress(std::span<const std::byte> data);
    void shutdown();
};
```

Isso é uma sugestão de API para o projeto destino, não uma classe existente aqui. `EmulatorMemory`, `HttpTransport`, `DiscImage`, `Status` e `Achievement` devem ser interfaces/tipos definidos no projeto que receber a integração.

## Detalhes de login pelo navegador

O servidor de [`ra_web_login.cpp`](../src/runtime/ra_web_login.cpp) é opcional. Ele escuta somente em loopback, usa um caminho aleatório, valida o cabeçalho `Host` e, quando presente, o `Origin`, limita o tamanho do POST e encerra após o login ou o tempo limite. O thread servidor recebe nome/senha e os transfere ao thread do jogo; a senha é sobrescrita após o uso. No Android essa opção de menu não é exibida; o login pode ser feito pela própria interface.

Para outro projeto, alternativas incluem formulário nativo do app ou integração suportada pelo serviço. Se adotar o servidor local, preserve a vinculação exclusiva a loopback, valide origem/host, limite entrada e duração, não registre credenciais e limpe a senha da memória após o uso.

## Configuração e dados persistidos

Este projeto guarda:

- `achievements`: ativação;
- `ra_user`: nome da conta;
- `ra_token`: token retornado após login;
- `ra_notifications`: pop-ups;
- `ra_encore`: permite reativar conquistas já obtidas, aplicado ao carregar o conjunto.

O token é uma credencial reutilizável. Em outro sistema, prefira armazenamento seguro do SO quando disponível (credential store/keystore) e evite expor o valor em logs, relatórios ou arquivos compartilhados.

## Particularidade dos troféus PS5

[`ps5/game/ps5_trophies.cpp`](../ps5/game/ps5_trophies.cpp) é uma integração paralela e específica do port PS5. Ela busca definições de gatilhos para o game ID fixo `3535`, grava os gatilhos localmente e usa o runtime `rcheevos` para avaliar memória e desbloquear troféus locais. Isso não é necessário para integrar conquistas online em outro projeto e não deve ser confundido com o fluxo principal de `rc_client`.

## Port PS5: `libc.prx`, módulos de sistema e rede

`libc.prx` **não é uma biblioteca do RetroAchievements**. Ela não implementa `rc_client`, não calcula hashes e não faz as chamadas HTTP ao site. É um módulo de runtime do ambiente PS5 Vulkan usado pelo port e entregue junto ao título. A integração online usa o backend PS5 em `ps5/game/ps5_http.cpp`, que chama as APIs de rede/HTTP do sistema; o `rcheevos` continua sendo a mesma dependência C do port desktop.

No fluxo de build deste repositório:

1. `ps5/tools/link-launcher.sh` intercepta a etapa de link do target e encaminha os objetos/arquivos estáticos a `ps5/tools/link.sh`.
2. `link.sh` exige `PS5_PAYLOAD_SDK` e `PS5_VULKAN`, incluindo `PS5_VULKAN/runtime/libc.prx`, como dependências do empacotamento.
3. Antes de copiar o módulo, valida `libc.prx` com o checksum publicado ao lado dele (`libc.prx.sha256`).
4. Cria a pasta do título e copia o arquivo para `<titleId>/sce_module/libc.prx`, ao lado de `eboot.bin` e `sce_sys/`.

Assim, no port para outro projeto, a exigência prática desta receita é distribuir o módulo correspondente à versão de PS5_Vulkan/runtime usada pelo build, no local `sce_module/libc.prx`, e manter a validação de integridade. O linker do projeto também precisa seguir a receita do ambiente PS5 para importar os símbolos necessários e montar o executável de título. Não copie um `libc.prx` arbitrário de outra versão nem o trate como substituto dos stubs/imports do SDK: alinhe-o com a stack de runtime escolhida e inspecione a pasta final do título.

### O que é necessário especificamente para RetroAchievements no PS5

- Compilar `rcheevos` para o target Prospero e linkar `mgs_snakes` com `rcheevos` (feito em `ps5/CMakeLists.txt`).
- Compilar `ps5/game/ps5_http.cpp`, que define o mesmo `rt::http::fetch` da interface comum, usando o backend HTTP do sistema.
- Inicializar pools de rede, SSL e HTTP (`sceNetPoolCreate`, `sceSslInit`, `sceHttpInit`) e fazer GET/POST, timeout, leitura da resposta e liberação dos handles (`sceHttp*`).
- Garantir que os imports necessários estejam disponíveis no título e que as dependências/modules exigidas pelo runtime estejam empacotadas. `libc.prx` pertence ao empacotamento/runtime geral do port; libSceHttp/libSceSsl pertencem ao transporte de rede. São dependências distintas.
- Executar as requisições em worker threads e entregar as respostas ao `rc_client` no thread que avança o runtime, como na integração comum.
- Para login no navegador, compilar o servidor local `ra_web_login.cpp` e abrir a URL com `sceSystemServiceLaunchWebBrowser` (adaptador `ps5::openBrowser`). A página local e o backend HTTP externo têm funções separadas.

O `ps5_http.cpp` deste repositório declara as funções `sceHttp*` usadas e cria o contexto HTTP uma vez, sob demanda. `sceHttpCreateTemplate` recebe o user agent; cada chamada cria template/conexão/request, habilita redirect e timeouts, transmite o corpo quando é POST, lê status/corpo e apaga os handles. HTTPS usa a infraestrutura SSL/certificados do sistema. Portanto, `libc.prx` sozinho não habilita rede: se o transporte falhar, verifique separadamente imports/módulos do sistema, inicialização da rede/SSL/HTTP, conectividade do console e o resultado registrado pelo backend.

No modelo de trophies locais do PS5, há ainda dependências próprias do Universal Data System e arquivos de trophy sob `sce_sys`; são independentes tanto de `libc.prx` quanto do login online do RetroAchievements.

## Arquivos principais para consulta

- Cliente, hash, eventos e progresso: [`achievements.cpp`](../src/runtime/achievements.cpp)
- API/fachada interna: [`achievements.h`](../src/runtime/achievements.h)
- HTTP e backends: [`http.h`](../src/runtime/http.h), [`http.cpp`](../src/runtime/http.cpp)
- Login pelo navegador: [`ra_web_login.cpp`](../src/runtime/ra_web_login.cpp)
- Opções e token persistido: [`settings.h`](../src/runtime/settings.h), [`settings.cpp`](../src/runtime/settings.cpp)
- UI e lista de conquistas: [`menu.cpp`](../src/runtime/gfx/menu.cpp)
- Chamada por quadro: [`hw.cpp`](../src/runtime/hw/hw.cpp)
- Build da dependência: [`CMakeLists.txt`](../CMakeLists.txt)
