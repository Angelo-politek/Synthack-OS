# custom-machines: decisioni (fase 0)

Ricerca fatta solo su documentazione pubblica e codice del repo, OS 1.42.

## Risultati

| Domanda | Risposta |
|---|---|
| Una portante libera? | No. Motori CPU #2 (`0x40014950`): macchine 0–7 → 0–7, 36–38 → 8–10, 44 → 11; le altre sono analogiche. Nessun id digitale libero. |
| Il menu delle macchine? | Lo patcha già il sampler (fine lista, nome, categoria, cursore, `SET_MACHINE`, manopola): una seconda mod sugli stessi siti va in conflitto. |
| Un meccanismo che c'è già? | Sì: il sampler mostra 45–48 come macchina 44 + tipo nella parola `0x1A` (overdrive, azzerata dal motore). Motore 11 = codice nostro. |
| Parametri di una macchina aggiunta | 8 parole `0x12–0x19` (manopole) + 8 extra di xparams `0x36–0x3D`: 16, p-lockabili. Il tipo è una nona parola. |
| Il trig sulla CPU #2 | `prep(pitch, st, params)`: flag di trig a `st+0x38`, `pitch = nota << 16`. |
| Pagine per tipo | syn-pages legge `pages` a ogni chiamata: l'host lo aggiorna per il tipo della traccia. |
| Play/stop del sequencer | Non documentato: ricerca a parte. |

## Decisione

`custom-machines` diventa l'**host della macchina 44**, estratto dal sampler:

- **CPU #1**: hook del menu (lista, nome, categoria, cursore, apertura, scelta, manopola), prototipi +20/+36 dei descrittori 497–504, registrazione in syn-pages, hook per blocco. Inoltra al cliente del tipo.
- **CPU #2**: prep/render del motore 11, inoltrati per tipo; azzera la parola del tipo prima dell'overdrive.
- **Clienti**: il sampler (tipi 0–3, comportamento invariato, stessi test) e RISER (tipo 4, categoria CUSTOM nel menu).
- I suoni salvati col sampler restano compatibili: il tipo resta in `0x1A`.
