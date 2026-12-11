# FanCurve PS4 — curva de temperatura → ventoinha (PS4 desbloqueado)

Payload para PS4 com GoldHEN que ajusta o **threshold (limite de
temperatura) da ventoinha conforme a temperatura da CPU** — quanto mais
quente, mais cedo a fan trabalha. Roda em segundo plano, sem tela. A
partir da 1.03, tem uma interface web opcional (navegador na rede
local) para ajustar a curva; sem rede, a fan continua funcionando
normalmente.

> **Testado em console real:** PS4 Fat CUH-1001A (modelo de lançamento),
> firmware **12.52**, GoldHEN. Em God of War (2018) a temperatura ficou
> em **63–65 °C** durante o jogo e o console ficou silencioso ao fechar
> o jogo. (Teste da 1.00; a 1.01 foi testada em Spider-Man, GoW 2018 e
> Ghost of Tsushima: 60 °C, 60 °C e 65 °C. A 1.02, com a curva contínua,
> deixou o Ghost of Tsushima em **62 °C** — mais fria e silenciosa que
> os 65 °C da 1.01. A 1.03 trouxe a interface web, confirmada no console
> (a página abriu no navegador do PS4 em `http://127.0.0.1:8080/`). A
> 1.04 redesenhou essa interface no estilo MSI Afterburner (tema escuro,
> medidor circular, gráfico da curva e sliders) e corrigiu o botão
> **Degraus** (o navegador do PS4 não clicava nele na primeira build);
> validada em laboratório — 97 testes de lógica — e no console a página
> abriu, o layout foi aprovado e o Degraus passou a funcionar. Falta só
> confirmar o teste de salvar a curva pela página. A 1.05 marca o preset
> atual na página (fica laranja o botão do preset ativo), deixa a opção
> selecionada (modo/tabela) laranja e aumenta os botões e os rádios, pra
> o clique não falhar no navegador do PS4; validada em laboratório —
> 116 testes de lógica — mas no console ela travava e reiniciava o PS4
> de vez em quando. A 1.06
> corrige um travamento: o log era escrito pelo loop da fan e pela
> thread web ao mesmo tempo, sem trava, e isso corrompia o arquivo e
> derrubava o processo; agora o log tem mutex. Validada em laboratório
> — 119 testes de lógica, incluindo 200 escritas concorrentes no log
> sem nenhuma linha corrompida — e confirmada no console ("agora sim",
> sem mais travamento/reinício). A 1.07 corrige a demora da página (o
> navegador pedia o favicon a cada abertura e o servidor atende uma
> conexão por vez); validada em laboratório — 125 testes de lógica —
> e aprovada para publicação. A 1.08 trouxe o botão Atualizar com a
> hora da leitura e o botão Parar payload na página; nos testes ela
> travou o PS4 algumas vezes, e a investigação mostrou que o problema
> era rodar duas versões ao mesmo tempo (a antiga no AutoRun e a nova
> por cima pelo LaunchPad, disputando o log) somado ao navegador do
> PS4, que é lento e frágil. A 1.09 traz as correções de uma auditoria
> completa do código, trava de instância única e aviso de versão nova
> na página; validada em laboratório — 148 testes de lógica — e no
> console, com uma instância só (página na porta 8080) aberta pelo
> celular/PC, funcionando normal. As versões 1.05 e 1.08, que tinham
> sido puladas, foram publicadas depois só para completar a sequência
> e deixar a evolução transparente. A 1.10 traz o medidor ao vivo na
> página (atualiza sozinho a cada 5 s, sem recarregar), log menos
> verboso, releitura do `curve.ini` só quando o arquivo muda e aviso
> quando o Mínimo está acima do T0 de fábrica; validada em
> laboratório — 174 testes de lógica — e no console, funcionando
> normal. Use sempre a mais nova.)

## Novidades da 1.10

- **Medidor ao vivo:** a página atualiza temperatura, threshold, hora
  da leitura e a linha verde do gráfico **sozinha, a cada 5 s**, sem
  recarregar e sem apagar o que você estiver editando nos sliders
  (consulta leve a `/status`; o botão Atualizar continua lá). No
  navegador do PS4, se a consulta não for suportada, a página
  funciona como antes.
- **Aviso de Mínimo acima do T0:** se o slider **Mínimo** ficar acima
  do T0 de fábrica, a curva não faz efeito (o threshold fica no
  padrão de fábrica) — agora a página mostra um aviso laranja e o log
  registra, em vez de simplesmente não acontecer nada.
- **Log menos verboso:** sem os dumps hexadecimais a cada aplicação
  nem a linha de reaplicação de 60 s; o log só registra quando o
  threshold muda de verdade (e os eventos importantes).
- **curve.ini só quando muda:** o arquivo de configuração só é relido
  quando muda de verdade (salvar pela página continua valendo em até
  5 s, como sempre).

## Novidades da 1.09

- **Correções de uma auditoria completa do código:** a página web não
  chama mais `gmtime` ao mesmo tempo que o loop principal (agora é
  `gmtime_r` em tudo, sem chamada de hora concorrente); abrir a página
  não mexe mais na histerese do modo Degraus (antes a exibição avançava
  o estado de controle); a restauração do threshold de fábrica confere
  só o byte do threshold, sem falso alarme de "FALHA ao restaurar"; um
  arquivo `stop` velho não derruba mais a carga; o buffer da página
  cresceu (12 KB) e o retorno é limitado, sem risco de estouro; os
  avisos de calor e de parada não travam mais o loop por 2 s.
- **Instância única:** se outro FanCurve já está rodando (AutoRun +
  rodar de novo pelo LaunchPad), a nova instância sai sem tocar na fan
  (trava com `flock`, liberada pelo kernel quando o processo morre).
  Rodar duas versões ao mesmo tempo disputando o log era o que travava
  o PS4 nos testes da 1.08 — deixe **uma versão só no AutoRun** e não
  rode outra por cima da que já está ativa.
- **Aviso de versão nova na página:** a página consulta o GitHub (pelo
  navegador do celular/PC, não pelo payload) e mostra um aviso quando
  há uma release mais nova, com link para baixar. O payload **não**
  baixa nem instala nada sozinho — atualizar continua sendo copiar o
  `.elf` novo, como sempre.
- **Controlar pelo celular/PC é o recomendado** (ver "Interface web"
  abaixo): página rápida e sliders/cliques precisos. O navegador do
  próprio PS4 é antigo, lento e frágil.

## Novidades da 1.08

> Publicada para completar a sequência e deixar a evolução
> transparente. Foi substituída pela 1.09 (que tem as correções acima);
> **use a 1.10**.

- **Botão Atualizar com a hora da leitura** ao lado do medidor, para
  reler a temperatura sem recarregar a página inteira no escuro.
- **Botão Parar payload** na página: restaura o threshold de fábrica e
  encerra o payload, sem precisar criar o arquivo `stop` na mão.
- **Nome "FanCurve PS4"** no título/cabeçalho da página, nas
  notificações e no log.

## Novidades da 1.07

- **Página abre mais rápido (favicon):** toda vez que a página abria,
  o navegador pedia também o favicon (`/favicon.ico`), uma segunda
  conexão — e como o servidor atende uma conexão por vez, isso somava
  uma espera inteira ao carregamento. Agora a página diz `<link
  rel="icon" href="data:,">` para o navegador nem pedir o favicon, e
  se ele pedir mesmo assim o servidor responde `204` vazio na hora, sem
  corpo. O resto é idêntico à 1.06. (Na 1.06 o fix ainda não estava: ele
  tinha sido revertido antes de publicar a 1.04 para a fonte bater com
  o binário testado.)
- **Nome do app e do repositório:** a partir desta versão o app passa a
  se chamar **FanCurve PS4** e o repositório, **FanCurve-PS4**.

## Novidades da 1.06

- **Correção de travamento (importante):** o log (`fancurve.log`) era
  escrito pelo loop da fan e pela thread da interface web ao mesmo
  tempo, sem trava. Dois `fprintf` no mesmo arquivo ao mesmo tempo
  corrompem o buffer e derrubam o processo — e a rotação do log
  (quando passa de 100 KB) fechava o arquivo enquanto a outra thread
  escrevia. Isso travava e reiniciava o PS4 de vez em quando, mainly
  ao salvar a curva pela página. Agora o log tem um mutex
  (`pthread_mutex`): só uma thread escreve por vez. Testado com 200
  escritas concorrentes no laboratório, sem nenhuma linha corrompida.

## Novidades da 1.05

> Publicada para completar a sequência e deixar a evolução
> transparente. Esta versão **travava e reiniciava o PS4** de vez em
> quando (corrigido na 1.06); **não use** — prefira a 1.10.

- **Preset atual marcado:** a página agora mostra **“Preset atual:
  Silencioso / Padrão / Frio”** e deixa o botão do preset ativo em
  laranja. Se a curva não bate com nenhum preset, mostra **“Curva
  personalizada”**. Dá pra ver o que foi salvo sem adivinhar.
- **Opção selecionada bem visível:** o modo (Contínuo/Degraus) e a
  tabela (10B/28B) selecionados ficam com a pílula laranja. Antes só
  a bolinha do rádio marcava, e no navegador do PS4 era difícil ver.
- **Cliques mais confiáveis:** rádios maiores (20 px), pílulas e
  botões com mais área de clique. O navegador do PS4 às vezes não
  registrava o clique nas bolinhas pequenas.

## Novidades da 1.04

- **Interface web redesenhada (estilo MSI Afterburner):** tema escuro,
  medidor circular de temperatura (igual ao mostrador do Afterburner),
  gráfico da curva com a posição da temperatura atual, sliders para os
  6 deltas e para o mínimo, e botões de preset. Mesma curva, mesmo
  servidor e mesmo funcionamento da 1.03 — só o visual mudou.
- **Botão Degraus corrigido:** na primeira build da 1.04 o navegador
  do PS4 não conseguia clicar no rádio **Degraus**; os rádios ganharam
  associação explícita rótulo/entrada (`for`/`id`) e área de clique
  maior (16 px). Confirmado no console.

## Novidades da 1.03

- **Interface web:** o payload serve uma página no navegador (PC ou
  celular) para ajustar a curva ao vivo, sem USB nem Xplorer. Ao
  carregar, ele mostra uma notificação com o endereço (ex.:
  `http://192.168.1.50:8080/`). A página mostra a temperatura e o
  threshold atuais, os 6 deltas, o mínimo, o modo e a tabela, com
  botões de preset (Silencioso / Padrão / Frio). Salvar grava o
  `curve.ini` e a nova curva vale em até 5 s. Sem senha (rede
  doméstica apenas); os valores são limitados (delta 0–40, mínimo
  50–80 °C). Se a rede ou a porta falhar, a interface desliga sozinha
  e a fan continua funcionando normalmente.
- A curva padrão é a mesma da 1.02.

## Interface web (ajustar a curva pelo navegador)

![Interface web da FanCurve 1.05 — estilo MSI Afterburner](docs/fancurve-web-1.05.png)

A página mostra a temperatura atual no medidor circular, o threshold,
o T0 de fábrica, o modo e a via; o gráfico desenha a curva com a
posição da temperatura atual (linha verde); os sliders ajustam os 6
deltas e o mínimo; os botões **Silencioso / Padrão / Frio** aplicam o
preset de uma vez e o preset ativo fica marcado em laranja (linha
**“Preset atual: …”**; se não bater com nenhum preset, mostra “Curva
personalizada”); a opção selecionada de modo e tabela também fica
laranja; **Salvar curva** grava o `curve.ini` e a nova curva
vale em até 5 s, sem reiniciar. Trocar a tabela (10B/28B) exige
reiniciar o payload.

**Recomendado: controlar pelo celular ou PC.** O ajuste é o mesmo,
mas no navegador do celular/PC a página carrega rápido e os sliders
e botões respondem com precisão — dá pra arrastar o slider até o
valor exato e o clique sempre registra. O navegador do próprio PS4
também abre a página, mas é antigo e lento, e às vezes o clique nas
opções não registra de primeira. Para ajustar a curva, prefira o
celular/PC.

1. Carregue a 1.10 pelo LaunchPad (AutoRun com Quadrado, como antes).
2. Descubra o endereço da página:
   - Ao carregar, aparece uma notificação na tela do PS4 com o
     endereço pronto, no formato **“FanCurve web:
     http://192.168.1.50:8080/”** (o número é o IP do seu PS4).
   - Se a notificação não mostrar o IP, veja em **Configurações →
     Rede → Ver status da conexão → Endereço IP**. O endereço da
     página é `http://` + esse IP + `:8080/` (ex.:
     `http://192.168.1.50:8080/`).
3. No navegador do celular ou do PC, **na mesma rede Wi-Fi do PS4**,
   abra esse endereço completo (com `http://` e o `:8080` no fim). No
   celular, se ele tentar usar os dados móveis, desligue-os para ele
   ficar no Wi-Fi. Dá pra abrir também no navegador do próprio PS4 em
   `http://127.0.0.1:8080/`, mas é lento (ver acima).
4. Ajuste os deltas, o mínimo, o modo e a tabela, e aperte
   **Salvar curva**. A nova curva vale em até 5 s, sem reiniciar.
   Trocar a tabela (10B/28B) exige reiniciar o payload.
5. Os botões **Silencioso / Padrão / Frio** aplicam o preset de uma
   vez.

## Novidades da 1.02

- **Curva contínua (padrão):** em vez de degraus de 5 °C, o delta sobe
  ~1 °C por grau de temperatura (rampa suave, interpolando os deltas
  do `curve.ini`). Para voltar aos degraus: `modo=degraus` no
  `curve.ini` (muda sem reiniciar; nos degraus vale a histerese de
  2 °C da 1.01).
- **Tabela de 28 bytes (opt-in, experimental):** `tabela=28` no
  `curve.ini` faz o payload usar a tabela completa de 28 bytes (o
  setpoint d0 em 8.8 ponto fixo, preservando a fração) em vez do
  perfil legado de 10 bytes. Se a tabela falhar, volta para o 10B
  sozinho. Precisa reiniciar o payload para valer. Padrão: `tabela=10`
  (o caminho provado). Nunca foi testado em hardware.
- **Arquivo `status.txt`:** uma linha com temperatura, faixa/threshold,
  T0 e via ativa, reescrita a cada ciclo — dá pra ver no Xplorer sem
  abrir o log.
- **Rotação do log:** o `fancurve.log` recomeça do zero ao passar de
  100 KB.

## Novidades da 1.01

- **Histerese de 2 °C na troca de faixa:** o cooler só muda de faixa
  quando a temperatura passa da fronteira com 2 °C de margem (sobe
  aos 67 °C em vez de 65 °C, desce aos 63 °C). Acaba o vai-e-vem do
  cooler quando a temperatura ronda a borda da faixa.
- **T0 de fábrica persistido:** o threshold de fábrica capturado é
  salvo no `stock.txt` e reusado na próxima carga. Se o console
  reiniciar quente (threshold ainda baixado), o payload não confunde
  o valor baixado com o de fábrica.
- **Aviso de temperatura alta:** notificação na tela quando a CPU
  passa de **75 °C** (libera para avisar de novo quando cai abaixo
  de 72 °C).
- A curva padrão é a mesma da 1.00.

## Como funciona

A cada 5 segundos o payload lê a temperatura da CPU e aplica um
threshold por faixa. O ponto de partida **T0 é lido do seu console** na
carga — nunca assume o valor do Pro (79 °C) nem de outro modelo.

No modo padrão (**contínuo**, 1.02), o delta sobe suavemente com a
temperatura (interpolando os valores da tabela abaixo). No modo
**degraus** (`modo=degraus` no `curve.ini`), o threshold muda por
faixa, com histerese de 2 °C na troca.

| Temp. CPU | Threshold aplicado |
|---|---|
| < 55 °C | T0 (fábrica, silencioso) |
| 55–60 °C | T0 − 4 |
| 60–65 °C | T0 − 9 |
| 65–70 °C | T0 − 14 |
| 70–75 °C | T0 − 19 |
| > 75 °C | T0 − 24 |

- **Mínimo absoluto: 50 °C.** O threshold nunca vai abaixo disso.
- **Histerese de 2 °C:** a faixa só muda quando a temperatura cruza a
  fronteira com 2 °C de margem, para o cooler não oscilar na borda.
- O payload só escreve quando o threshold precisa mudar; reaplica a
  cada 60 s por segurança (caso outro app resete o valor).
- A fan sobe **gradualmente (~1 minuto)**, não de uma vez — é o
  controlador do firmware, não um defeito.
- A curva é relida do `curve.ini` a cada ciclo: edite e salve sem
  reiniciar o payload.

Exemplo (se o T0 do seu console for 79 °C): a 62 °C o threshold vai
para 70 °C; a 77 °C vai para 55 °C.

## Por que um payload e não um `.pkg`

Porque o `.pkg` não abre: o iniciador do sistema rejeita pacotes
feitos com o toolchain aberto (erros de SKU / "dados corrompidos").
O payload pula o problema inteiro — não há pacote, SFO, licença nem
cheque de SKU: o GoldHEN carrega o ELF direto na memória. O preço é
que o payload precisa ser carregado de novo a cada desbloqueio (veja
o AutoRun abaixo, que resolve isso).

## Requisitos

- PS4 desbloqueado com **GoldHEN 2.4b18.10 ou mais novo** (o
  PayLoader/LaunchPad só existe a partir dessa versão).
- Firmware **12.52** (testado); deve funcionar em outros firmwares
  com GoldHEN, mas não foi testado neles.
- **PS4-Xplorer** instalado (para copiar o arquivo para dentro do
  PS4) — baixe em <https://pkg-zone.com/details/LAPY20009>
  (versão 2.06 ou mais nova, compatível com 12.52).
- Um pendrive formatado em **exFAT**.

## Instalação (via USB, sem rede)

O LaunchPad do GoldHEN só lista payloads que já estão na **memória
interna do PS4**, na pasta `/data/payloads/`. Colocar o `.elf` numa
pasta `payloads` no pendrive **não funciona** — é preciso copiar o
arquivo para dentro do console primeiro.

1. Baixe o `FanCurve-Payload-1.10.elf` (abaixo, em
   [Releases](https://github.com/ItsNotNILO/FanCurve-PS4/releases)
   ou neste repositório) e copie para o pendrive.
2. Plugue o pendrive no PS4, com o GoldHEN ativo.
3. Abra o **PS4-Xplorer**.
4. Aperte o direcional para a **esquerda** para abrir o pendrive
   (`/mnt/usb0`) e ache o `FanCurve-Payload-1.10.elf`.
5. Aperte **Triângulo** (menu) e escolha **Copiar**.
6. Navegue até `/data`. Se não existir uma pasta chamada `payloads`
   dentro de `/data`, crie uma (**Triângulo → Criar pasta →
   `payloads`**).
7. Entre em `/data/payloads/` e aperte **Triângulo → Colar**.
8. Confirme que o arquivo está lá dentro. (Depois disso o pendrive
   pode sair — o arquivo já está no PS4.)

## Como rodar

1. Com o GoldHEN ativo, abra o menu do GoldHEN.
2. **Utilities → PayLoader → LaunchPad**.
3. Selecione o `FanCurve-Payload-1.10.elf` e aperte **X**.
4. Vai aparecer a notificação **"FanCurve ativo - T0 __ °C"**.
   Pronto — a curva já está funcionando.

### Automático a cada desbloqueio (AutoRun)

No LaunchPad, com o FanCurve selecionado, aperte **Quadrado** para
colocar no AutoRun. A partir daí o GoldHEN inicia o FanCurve sozinho
toda vez que você fizer o desbloqueio, sem precisar abrir o
LaunchPad. Para tirar do automático, volte lá e aperte Quadrado de
novo.

### Também dá para carregar pela rede

Se preferir, envie o `.elf` para o BinLoader do GoldHEN (porta
**9021**) com o `orbis-deploy` (vem com o SDK) ou qualquer enviador
de payload (NetCat GUI, PS4 Payload Sender, etc.):

```sh
orbis-deploy -h <IP-DO-PS4> -p 9021 FanCurve-Payload-1.10.elf
```

## Ajustando a curva

A curva fica em `/data/fancurve/curve.ini` (criado automaticamente na
primeira carga, com a curva padrão). Edite os números e salve — o
payload lê o arquivo de novo a cada ciclo, **sem precisar reiniciar**.

```
delta_below_55=0
delta_55_60=4
delta_60_65=9
delta_65_70=14
delta_70_75=19
delta_above_75=24
min_threshold=50
```

`delta` = quantos graus **abaixo** do threshold de fábrica (T0) aplicar
naquela faixa. Números maiores = cooler trabalha mais cedo (mais frio,
mais barulho). Números menores = mais silencioso (mais quente).
Deltas negativos viram 0; `min_threshold` abaixo de 50 vira 50.

### Curvas prontas (pasta `presets/`)

| Arquivo | Deltas | Perfil |
|---|---|---|
| `curva-silencioso.ini` | 0, 2, 4, 6, 8, 10 | Cooler mais calmo, temperatura um pouco maior |
| `curva-padrao.ini` | 0, 4, 9, 14, 19, 24 | Equilibrada (a que vem no payload) |
| `curva-frio.ini` | 0, 6, 12, 18, 24, 30 | Cooler trabalha mais, temperatura mais baixa |

Para usar uma delas: copie o arquivo para `/data/fancurve/curve.ini`
(substituindo o atual) pelo PS4-Xplorer. Vale na hora.

## Arquivos no PS4 (`/data/fancurve/`)

- **`curve.ini`** — a curva (veja acima).
- **`fancurve.log`** — registro com hora (UTC) de tudo: T0 capturado,
  perfil ICC antes/depois de cada aplicação, cada mudança de
  threshold, erros e restauração.
- **`stock.txt`** — o threshold de fábrica capturado na carga.
- **`fancurve.pid`** — o PID do processo (para encerrar por sinal).
- **`stop`** — não existe por padrão; **crie esse arquivo vazio para
  parar** o payload (veja abaixo).

## Como parar (e restaurar o padrão de fábrica)

1. **Arquivo `stop` (recomendado):** crie um arquivo vazio chamado
   `stop` dentro de `/data/fancurve/` (pelo PS4-Xplorer). Em até 5 s
   o payload restaura o threshold de fábrica, apaga o arquivo `stop`
   e sai.
2. **Matar o processo:** leia o PID em `/data/fancurve/fancurve.pid`
   e mate o processo (SIGTERM/SIGINT/SIGHUP). O payload restaura o
   threshold antes de sair.
3. **Reiniciar o PS4:** para o payload (ele não fica instalado). O
   threshold volta ao padrão de fábrica quando o console esfria
   abaixo de 55 °C (o payload escreve o T0 de volta ao esfriar) —
   se quiser garantir na hora, desligue a fonte da tomada, que
   reseta o valor guardado no SYSCON.

## O que observar no teste

1. Carregue o payload e espere a notificação "FanCurve ativo".
2. Abra `/data/fancurve/fancurve.log` e confira o **T0 capturado** e
   o perfil ICC (10 bytes em hexadecimal).
3. Jogue algo pesado por ~10 minutos e veja se a fan responde mais
   cedo que o normal. A cada mudança de faixa, o log registra
   `temp __ C faixa ___ -> threshold __ C` com os bytes ICC
   antes/depois.
4. Para parar, crie o arquivo `stop` e confira no log a linha
   `threshold restaurado: T0=__ C`.

## Solução de problemas

- **Nada aparece no LaunchPad:** o arquivo precisa estar em
  `/data/payloads/` na memória interna (não no pendrive, não numa
  subpasta). Confira também se o GoldHEN é 2.4b18.10 ou mais novo.
- **Nenhuma notificação e nada no log:** o GoldHEN precisa estar
  ativo antes de carregar o payload. Confira o IP do PS4 (se for
  pela rede) e se o BinLoader (porta 9021) está habilitado.
- **Log diz que não abriu `/dev/icc_fan`:** o payload não está
  rodando com privilégio suficiente — recarregue com o GoldHEN
  ativo.
- **Log diz que não leu o threshold (T0):** o ICC não respondeu; o
  payload sai sem tocar na fan. Tente recarregar.
- **Threshold não muda:** veja `fancurve.log` — ele diz se a
  leitura de temperatura falhou (o payload segura o último
  threshold e tenta de novo a cada 5 s).
- **Fan ficou alta depois de parar:** crie o arquivo `stop` (ele
  restaura) ou desligue a fonte da tomada (reseta o padrão).

## Limites honestos (leia antes de reclamar que "não funciona")

- **Sem % direto de duty.** O opcode de duty manual é **recusado
  pelo SYSCON em hardware retail**; a curva mexe no threshold e o
  firmware decide a velocidade da fan.
- **Sem leitura de RPM ao vivo.** Não existe RPM exposto.
- **Só o perfil legado de 10 bytes.** O caminho da tabela de 28
  bytes não é usado aqui: ele nunca foi testado em hardware. É uma
  opção futura, não desta versão.
- **Sem tela e sem controle.** Não há interface: o acompanhamento é
  pelo log e pelas notificações.
- **Fat CUH-1001A (modelo de lançamento):** é um console de 12+
  anos. Se ele já faz muito barulho ou passa de 85 °C jogando, o
  problema quase sempre é pasta térmica ressecada e poeira — nenhuma
  curva resolve isso; repaste + limpeza resolvem. 70–85 °C em jogo é
  considerado normal nesse modelo; 90 °C é hora de repaste.

## Como funciona (resumo técnico)

- `/dev/icc_fan`, ioctl `0xC01C8F07` (set) / `0xC01C8F08` (get),
  perfil de 10 bytes: lê o perfil atual, troca só o **byte 5**
  (graus inteiros do setpoint da zona 0), escreve e confirma por
  releitura. A verificação por releitura dispensa checar a palavra
  de status: se o SYSCON recusasse a escrita, a releitura não
  bateria.
- **Temperatura:** `sceKernelGetCpuTemperature` (primária);
  op 8 do `/dev/icc_fan` (u16 @16) como reserva.
- **Loop:** ciclo de 5 s (fatiado em 500 ms para o arquivo `stop`
  responder rápido), escreve só quando o alvo muda, reaplica a
  cada 60 s.
- **Sem jailbreak no código:** payloads carregados pelo GoldHEN já
  rodam com acesso de root.

## Como compilar

```sh
git clone https://github.com/ps4-payload-dev/sdk.git
cd sdk && make && make install   # instala em /opt/ps4-payload-sdk
export PS4_PAYLOAD_SDK=/opt/ps4-payload-sdk
git clone https://github.com/ItsNotNILO/FanCurve-PS4.git
cd FanCurve && make
```

Compila com o `orbis-clang` do SDK (clang 18 + lld). O binário é um
ELF 64-bit PIE x86-64. O `FanCurve-Payload-1.10.elf` que acompanha o
repositório é o binário da 1.10 (md5
`5e7a6927e322627d4b66327ac2576095`). A 1.09, com as correções da
auditoria e a instância única, tem md5
`3abe0e393714222edeb3b280b57105e6`. A 1.08, com o botão Atualizar e o
Parar payload, tem md5 `2ecc9f1723103caf5d38c2112fdf3fdf`; a 1.07, com o
fix do favicon, tem md5 `a5b9be76489f9a62fa0d2ee685d7e4a0`. A 1.06, com o
log thread-safe (mutex),
tem md5 `20cb376c17900ed9db9013148c13d949`; a 1.05, com o preset atual marcado
e os cliques maiores, tem md5 `791cf017ee8eb9ff4069b49cbb4d9496`; a 1.04,
cuja interface web e o botão Degraus foram confirmados no console, tem md5
`78a066e5376909967731edc71adb29b7`; a 1.03, cuja interface web foi
confirmada no console, tem md5 `6d71d6bb7c3e474b8d3dfbd18f507d14`; a 1.02, testada no console real, tem
md5 `ac3757207385639943c86f874793501b`; a 1.01, `23cfca29ee7989c064891c4fa019a405`;
a 1.00, `710ce745d35d14e26be4f852814d18bc`.

## Arquivos do projeto

```
FanCurve-Payload-1.10.elf   payload pronto para carregar (1.10)
main.c                      o payload (C, ps4-payload-dev/sdk)
Makefile                    build com o SDK
curve.ini                   curva padrao
presets/                    curvas prontas (silencioso/padrao/frio)
docs/fancurve-web-1.04.png  imagem do layout da interface web 1.04
docs/fancurve-web-1.05.png  imagem do layout da interface web 1.05
README.md                   este arquivo
LICENSE                     licenca MIT
```

## Créditos

O código deste payload foi escrito do zero; ele segue a **abordagem**
dos projetos abaixo (o mecanismo — ioctl, byte 5 — é um fato técnico,
não código copiado):

- **grimstatic, "Fan control v1.1"** (payload-fan-control-ps4) —
  modelo de estrutura: perfil de 10 bytes, read-modify-write só do
  byte 5 + verificação por releitura, log com bytes ICC, testado no
  PS4 Pro FW 12.52.
- **Scene-Collective, ps4-fan-threshold** — mesmo mecanismo, perfil
  de 10 bytes, byte 5.
- **RetroGamer74, PS4_Fan_Booster** — mesmo mecanismo.
- **Zer0xFF**, gist "PS4.fan_icc" — pesquisa original do ICC e da
  fan: threshold byte 5, 79 °C no Pro, reset ao desligar a fonte,
  perigo do threshold 0.
- **ps4-payload-dev/sdk** (GPLv3) — SDK usado para compilar o
  payload.
- **saudid0s/WebRTE** — tabela de 28 bytes e opcodes do ICC
  (referência para a opção futura; não usada nesta versão).

## Aviso

Homebrew para console desbloqueado. Use por sua conta e risco. Não é
afiliado à Sony nem ao GoldHEN. Não me responsabilizo por danos ao
console — faça backup dos seus saves e use com bom senso.
