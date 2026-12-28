# CLAUDE.md — ASPAFER-3D

Projetos de ferromodelismo da ASPAFER publicados para consulta (GPL v3). Idioma: português.

## ONDE ESTA CADA COISA
- `README.md`: índice dos projetos.
- `LEIA_ME_BANCADA.md`: estado de teste de cada item. Ler antes de afirmar que algo funciona.
- `SOBRE_O_PROJETO.md`: a história do projeto.
- `CityFX-V1/`: decoder DCC de iluminação, ATtiny2313A (C).
- `CityFX-V2/`: ATtiny4313, placa V1 e sinais APA102 (C e placas).
- `ServoPoint/`: esquemas da placa antiga com PIC 12F629 (não fabricar).
- `Virador-ASPAFER/`: virador de locomotivas, PIC16F84A, programa original de 2007.
- `TRUQUE_D_HO/`: truque D em HO (STL, ainda sem teste).

## REGRAS
- Versão nova de firmware é arquivo novo (`Vx.y.z`); nunca editar o anterior.
- Sem registro de bancada, o item não é "testado".
- Nunca ligar DCC direto em LED APA102.
- Arquivos de terceiros sem licença de redistribuição ficam só como link.
- Repositório público: nada de senhas, chaves ou dados pessoais.
- Nada é apagado, movido ou renomeado sem o OK do autor.

## GIT
- Branch própria a partir de `main` e Pull Request; o autor decide o merge.
