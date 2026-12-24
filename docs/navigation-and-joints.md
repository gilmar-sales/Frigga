# Navegação e juntas físicas

## Cena de teste no Editor

1. Adicione um cubo como chão. Em **Rigid Body**, use movimento estático, caixa com semiextensões de 12, 0,5 e 12 metros e posição em Y de −0,5. Deixe o sensor desligado.
2. Adicione **Nav Mesh Surface** a uma entidade. Marque **Draw mesh in Play** para visualizar as bordas no viewport de gameplay. Uma superfície vale para toda a cena.
3. Posicione outra entidade em (0, 0, 0). Adicione **Nav Patrol**. O Editor inclui **Nav Agent** e o transform se necessário.
4. Adicione os pontos (5, 0, 0), (5, 0, 5) e (0, 0, 0). Marque **Loop** e defina **Wait (s)**. O tempo de espera também se aplica antes da primeira partida.
5. Entre em Play. O agente deve seguir o circuito. Use **Base offset** se a origem do modelo ficar acima dos pés. O eixo frontal é +Z.
6. Para testar perseguição, substitua **Nav Patrol** por **Nav Follow**. Informe o nome exato de outra entidade com transform. A rota é recalculada quando o alvo se desloca além de **Repath distance**. Use nomes únicos e atualize a referência ao renomear o alvo.

## Superfície e agentes

O primeiro tick de NavigationSystem em Main gera a malha em memória com Recast. A entrada inclui os triângulos dos corpos estáticos da Jolt selecionados pela máscara e o terreno transformado para coordenadas de mundo. O bit zero seleciona a camada 0. Sensores e corpos móveis ficam de fora. A máscara só filtra corpos físicos. Um mesh visual precisa de um collider para participar.

Escolha altura, raio, degrau e inclinação para o maior agente que precisa atravessar a cena. A altura e o raio individuais do agente também são usados pelo DetourCrowd. Aumentar a resolução reduz o tamanho das células e aumenta o custo do bake. Esta versão usa uma malha única, com limite de 16.777.216 células e 256 agentes por cena. A geração é síncrona. Se não houver polígonos, confira o tamanho do piso, a máscara, o espaço livre, a inclinação e a resolução.

Agentes sem corpo atualizam o transform. Em corpos dinâmicos, a navegação comanda a velocidade horizontal e preserva a velocidade vertical. Evite combinar outros controladores de movimento com o mesmo agente. O desvio local considera outros agentes. Obstáculos móveis sem agente não são inseridos automaticamente na malha.

## Gameplay em ECS

Injete `skr::Arc<fg::NavigationController>` no sistema de gameplay. Para movimento manual, use uma entidade com Nav Agent sem os comportamentos automáticos.

```cpp
// Quando o jogador escolhe um destino em coordenadas de mundo.
navigation->SetDestination(entity, fra::Vec3{5.0f, 0.0f, 3.0f});

// Em uma atualização posterior.
const auto state = navigation->GetState(entity);
if(state == fg::NavAgentState::Unreachable || state == fg::NavAgentState::OffMesh)
{
    navigation->Stop(entity);
}
```

SetDestination registra a intenção. O retorno indica se a entidade tem um agente. Aguarde a atualização do sistema para consultar o resultado. Os estados são Idle, Moving, Arrived, Unreachable e OffMesh. Um ponto próximo pode ser projetado no piso. FindPath rejeita caminhos parciais e corredores que excedem o buffer de 256 polígonos. FindNearestPoint permite consultar a projeção antes de enviar o destino.

Após alterar a geometria física estática ou o terreno, chame RequestRebuild. A reconstrução ocorre no próximo tick em Play. Em caso de falha, corrija a entrada e solicite outra reconstrução. Evite consultas simultâneas durante o bake. Stop do Editor descarta a malha e a multidão.

## Juntas da Jolt

Adicione **Physics Joint** ao corpo que será restringido. Pelo menos um corpo precisa ser dinâmico. Deixe **Connected entity** vazio para fixar ao mundo ou informe o nome de outro corpo. As âncoras locais usam o centro de massa como origem. **Auto connected anchor** alinha a segunda âncora à primeira na criação. Para uma corda até o mundo, desative essa opção e informe o deslocamento da segunda âncora em relação à primeira.

| Tipo | Movimento | Ajustes |
| --- | --- | --- |
| Fixed | Mantém a pose relativa | Âncoras |
| Point | Rotação livre em torno de um ponto | Âncoras |
| Distance | Distância entre âncoras | Mínimo e máximo em metros |
| Hinge | Rotação em um eixo | Limites em radianos e motor |
| Slider | Translação em um eixo | Limites em metros e motor |
| Cone | Inclinação limitada | Meio ângulo em radianos |
| Swing Twist | Inclinação e torção | Cone e limites de torção em radianos |

No Hinge, o alvo de velocidade usa rad/s e o de posição usa radianos. No Slider, use m/s e metros. Aplique o limite em N·m ou N, respectivamente. O modo e o alvo do motor podem mudar em Play. A configuração estrutural é lida na criação da junta.

## Compatibilidade

Cenas e prefabs usam a versão 13. Os novos campos são opcionais. Arquivos anteriores continuam carregando sem esses componentes e passam à versão atual ao salvar ou executar **File → Migrate Project Files**. Rotas, índices da multidão, handles físicos e estado de execução não são persistidos. Recompile os módulos de gameplay com a ABI 17.
