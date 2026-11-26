# Spec: dibujar curvas de automatización

Estado: borrador, sin implementar.

## Problema

El motor ya reproduce curvas de automatización por slot y por control
(`SongUserData::lanes`, `CompiledAutomation`, `Session::processSpan`), y las
copia, mueve y borra con los slots y con *Copy*. Pero desde `dd9560b` no hay
ninguna forma de crearlas en la app: el grabador de pasadas se fue con el botón
Rec de tonos. Hoy una curva solo existe si se escribe a mano en `user.json`.

Lo más fino que se puede dibujar hoy es el volumen de la guitarra:

- *Fade in* y *Fade out* hacen una recta a lo largo de todo el rango.
- Arrastrar un pad fija un nivel constante en todo el pad.

Eso alcanza para el volumen, pero no para mover un delay mix en un fill o abrir
un filtro a lo largo de cuatro compases.

## Objetivo

Un editor de curvas que llena el espacio de los pads con **el rango elegido**,
pensado para frases de 4 u 8 compases:

- se dibuja con el dedo o el mouse con resolución de corchea o semicorchea;
- se escucha mientras se edita;
- se pasa a la frase siguiente sin salir del editor.

## Fuera de alcance (v1)

- Curvas con tensión (bezier). El modelo sigue siendo lineal punto a punto; un
  trazo a mano alzada aproxima curvas con varios puntos.
- Grabar moviendo un control en tiempo real (mod strip, pedal de expresión). Va
  como fase 2, más abajo.
- Automatizar los faders de slot (siguen sin poder automatizarse, como dice el
  formato).
- El plugin: no tiene canciones y no cambia.

## Cómo se entra

1. **Botón *Curves* en el header**, al lado de *Copy*. Aparece solo con un rango
   elegido, igual que *Copy*, *Fade in* y *Fade out*.
   - Abre el editor en lugar de la grilla de pads, como *Edit* abre el
     constructor de tonos.
   - Tocarlo de nuevo, o *Done* dentro del editor, vuelve a los pads.
2. **Desde el constructor de tonos.** Al mantener apretado un control (el menú
   donde está *Move with an LFO*) aparece una sección nueva, *This song*, con la
   opción *Draw in this song*.
   - Abre el editor con ese control enfocado, en el slot que se está editando.
   - Si no hay rango, el editor elige la frase de 4 compases que contiene el
     cabezal y la fija como rango. Así el resto de la pantalla (Loop, Copy,
     fades) queda coherente.
3. **Desde la marca de "automatizado".** La marca que el constructor ya dibuja en
   un control con curva (`ValueBar::setMarked`) pasa a ser tocable y hace lo
   mismo que *Draw in this song*.

Solo hay editor con una canción cargada y sin una toma grabando, por la misma
regla que ya rige para las demás ediciones de la canción.

## Lo que muestra

El editor ocupa exactamente el área de `PadGrid`, el rectángulo que hoy
comparten `grid` y `editor` en `PerformScreen::resized`. El mod strip, el header
y la fila de abajo no cambian.

```
┌───────────────────────────────────────────────────────────────┐
│ [B·Delay Mix ▾] [Volume] [A·Cutoff] [+]   1/8 ▾  Draw|Line|Pts  Done │  barra (32–36 pt)
├───────────────────────────────────────────────────────────────┤
│ verso1 17        18          19          20         │ siguiente │  franja de compases y secciones
│ ┊   ┊   ┊   ┊ ┃ ┊   ┊   ┊   ┊ ┃ ┊   ┊   ┊   ┊ ┃ ┊   ┊   ┊   ┊ ┊     │
│              ╱‾‾‾‾‾‾‾╲                          │           │
│ - - - - - - ╱ - - - - ╲- - - - - - - - (tono) - │- - - - -  │  carril enfocado
│ ▁▂▃▂▁▂▅▇▅▂ ╱ ▁▂▃▂▁▂▅▇╲▂▁▂▃▂▁▂▅▇▅▂▁▂▃▂▁▂▅▇▅▂▁▂▃  │           │  (toma de referencia de fondo)
├───────────────────────────────────────────────────────────────┤
│ A A A A A A A A B B B B B B B B B B B B B B B B │           │  qué tono suena
└───────────────────────────────────────────────────────────────┘
```

**Eje horizontal: el rango.**

- El rango ocupa todo el ancho, salvo un margen chico a la derecha (un pulso,
  atenuado) que muestra cómo sigue la curva después del rango. Ese margen no se
  edita.
- Con 4 compases en un teléfono apaisado (unos 680 pt de ancho útil) quedan
  ~165 pt por compás, ~41 pt por negra y ~20 pt por corchea: se puede tocar con
  el dedo.
- Con 8 compases, ~20 pt por negra; ahí la grilla por defecto pasa a negra.
- Un rango largo (16 compases o más) funciona igual, con la grilla más gruesa.

**Franja de arriba.**

- Números de compás y nombre de sección donde empieza una, con el color de la
  sección como en los pads.
- Líneas de compás marcadas, de pulso tenues y de grilla más tenues.

**Carril enfocado.** Ocupa casi toda la altura.

- La curva es una línea con relleno suave debajo, en el color del slot si tiene
  uno.
- Los puntos solo se dibujan como manijas en la herramienta *Points*.
- Una línea punteada marca el valor propio del tono, que es lo que suena antes
  del primer punto.
- La lectura usa las unidades del control: `ParamSpec::text`, el mismo formato
  que el constructor (*Cutoff 2.4 kHz*, *1/8*, *+3.0 dB*).
  - Al arrastrar se muestra junto al dedo.
  - En reposo, la lectura en el cabezal y en los extremos del rango.
- De fondo, muy tenue, va la forma de onda de la toma de referencia (ya existe
  `drawWaveform`). Sirve para ubicar la automatización contra lo que se toca.

**Banda de tonos abajo.**

- Una franja delgada con la letra y el color del tono que suena en cada tramo
  (`slotsIn`, `slotAt`).
- Donde el slot del carril enfocado no suena, el carril se ve atenuado pero sigue
  siendo editable. Hay una razón: la automatización se aplica a la cadena aunque
  no esté al frente, y la cola de un delay se sigue oyendo después de cambiar de
  tono.

**El cabezal** cruza el editor mientras suena, como en los pads.

**Otros carriles.** En Mac, con altura de sobra, los demás carriles que tienen
puntos en el rango se ven como tiras finas (~18 pt) debajo del enfocado. Tocar
una tira la enfoca. En el teléfono solo se ve el carril enfocado y los demás
quedan como chips en la barra.

## La barra del editor

- **Chips de carril**, uno por carril visible, con el formato `B · Delay Mix`
  (slot y nombre del control) o `Volume` para el pedal de volumen.
  - Aparecen los carriles con puntos dentro del rango, más el último que se
    editó.
  - Tocar un chip lo enfoca. Mantenerlo abre un menú: *Clear in range*,
    *Clear whole song* y *Show in tone builder*.
- **`+`** agrega un carril con un menú *slot → bloque → control*.
  - Arriba van los slots que suenan en el rango, en el orden en que suenan; los
    demás debajo.
  - El control del mod strip de cada tono va primero dentro de su bloque, porque
    es el control expresivo que el usuario ya eligió.
  - Las LFO no pueden automatizar sus propios ruteos. Sus controles sí se pueden
    automatizar (Depth, Rate, etc.).
- **Grilla**: *1 bar, 1/2, 1/4, 1/8, 1/16, Off*.
  - Por defecto, la más fina que deja al menos ~18 pt por celda en pantalla.
  - Se recuerda por dispositivo, no por canción.
- **Herramientas**: *Draw | Line | Points*. Ver abajo.
- **Done** cierra el editor.

En el teléfono la barra no entra entera. Los chips se desplazan
horizontalmente, y grilla y herramientas se compactan en dos botones con menú.

## Gestos

Cada gesto, desde que el dedo baja hasta que sube, es **un paso de deshacer**
(usa el `History` del controller), y se oye en cuanto termina. Mientras se
arrastra, la curva nueva se dibuja pero no se aplica al audio; ver Preguntas
abiertas.

### Draw (por defecto)

Mano alzada.

- El trazo reemplaza la curva entre la celda de la grilla donde empezó y la
  celda donde terminó; fuera de ese tramo no cambia nada.
- Se toma un valor por celda de grilla: el último por el que pasó el dedo en esa
  celda.
- Con la grilla en *Off*, los puntos del trazo se simplifican con
  Ramer-Douglas-Peucker con tolerancia ~1 % del alto para no llenar el archivo.
- Entre valores la curva interpola linealmente. Un trazo a 1/8 en 4 compases
  deja como mucho 32 puntos.
- Ir y volver dentro del mismo trazo vale: gana lo último que pasó por cada
  celda.

### Line

Recta del punto donde baja el dedo al punto donde sube, cada extremo ajustado a
la grilla.

- Reemplaza lo que había entre los dos extremos.
- Con la grilla *1 bar* y el rango entero, es un fade de cualquier control.
- *Shift* en Mac fuerza una recta horizontal (valor constante).

### Points

- **Tocar sobre la línea** agrega un punto ahí.
- **Arrastrar un punto** lo mueve: el tiempo se ajusta a la grilla y el valor es
  libre. *Shift* en Mac ajusta el valor al 1 %.
  - No puede pasar a los puntos vecinos.
  - Dos puntos en el mismo pulso son un salto, como ya permite `tidy`.
- **Arrastrar un tramo** (la línea entre dos puntos) hacia arriba o abajo mueve
  sus dos extremos juntos, como arrastrar un pad cambia su nivel.
- **Doble toque sobre un punto** lo borra.

### Gestos en cualquier herramienta

- **Doble toque en una zona vacía** devuelve la celda de grilla bajo el dedo al
  valor que tenía antes del rango (ver *Reset in range*).
- **Pellizcar o hacer scroll horizontal no hace zoom.** El rango manda; para ver
  más se agranda el rango.

### Controles de un paso (switch y opciones)

El encendido de un bloque (`.on`) y los controles con `steps > 0` (el `time` de
un delay, el `rate` de un stutter) son de valores discretos.

- Se dibujan como escalones: cada celda toma una opción y se pinta como bloque
  con su etiqueta (*On/Off*, *1/8*, *1/4*).
- *Draw* asigna a cada celda la opción más cercana a la altura del dedo.
- *Line* no se usa en estos controles; actúa como *Draw*.
- *Points* mueve los bordes entre escalones.

Hay que corregir algo en el núcleo para estos controles: hoy `valueAt` solo hace
escalones para `isSwitch`. Un control con `steps > 0` interpola linealmente
entre puntos y salta a mitad de camino al redondearse a la opción más cercana.
El editor escribe dos puntos por cambio, así que en la práctica escalona, pero
`CompiledAutomation::Lane` debería tratar `steps > 0` como escalón para que no
dependa de eso.

### Acciones de rango sobre el carril enfocado

Menú *Shape* en la barra, o mantener apretado el chip:

- **Ramp up / Ramp down**: recta del mínimo al máximo, o al revés, a lo largo
  del rango. Es lo mismo que *Fade in* y *Fade out*, pero para cualquier
  control.
- **Hold**: valor constante en todo el rango. Toma el valor en el inicio del
  rango, y después se ajusta arrastrando el tramo.
- **Reset in range**: el rango vuelve a lo que sonaría sin estos puntos. Se
  borran los puntos dentro del rango y la curva queda continua con lo que había
  antes y después.

## Moverse entre frases

En el editor, `<` y `>` del header dejan de cambiar de canción y **mueven el rango
su propio largo** hacia atrás o adelante: el siguiente grupo de 4 u 8 compases.

- Si el loop está prendido, se mueve con el rango.
- Con un rango que no es múltiplo de compás, el corrimiento igual se ajusta a
  compás.
- Al llegar al final de la canción, el rango se recorta.

Así se trabaja frase por frase sin volver a los pads. Para replicar una frase en
otros versos ya existe *Copy*, que copia las curvas.

## Escuchar

- *Play* y *Loop* funcionan igual que en los pads. Con el loop prendido, una
  frase se puede editar mientras da vueltas.
- Al terminar cada gesto, la canción se vuelve a preparar con las curvas nuevas
  y `Session::replaceSong` las toma sin cortar la reproducción. Hay que revisar
  que eso sea liviano: hoy prepara la canción entera; ver Riesgos.
- Mientras se arrastra un punto con la canción parada, el control sigue al dedo:
  se escucha tocando la guitarra encima, igual que al mover el control en el
  constructor. Esto se hace con `Chain::set` directo y no con la curva. Al
  soltar, la curva vuelve a mandar.

## El volumen es un carril más

El pedal de volumen (`SongUserData::volume`) aparece como el carril `Volume`, sin
slot.

- Así se ve y se refina lo que dejaron *Fade in*, *Fade out* y los niveles por
  pad: un fade que arranca en el pulso 3 o un hueco de una corchea.
- La lectura va en dB; la ganancia es la posición al cuadrado, como ya define
  `volumeGain`.
- *Fade in*, *Fade out* y arrastrar un pad siguen como atajos y escriben en el
  mismo carril.

## Los pads

- Un pad que tiene automatización de algún control (puntos dentro de su tramo, o
  una curva que cambia dentro de él) muestra una marca chica abajo a la
  izquierda, a la altura de la letra del tono. Así se ve desde la grilla dónde
  hay curvas.
- El volumen se sigue dibujando como hasta ahora.
- No se dibujan las curvas de otros controles en los pads: con varios carriles
  sería ruido.

## Modelo y núcleo

No cambia el formato de `user.json`: puntos `[beat, valor]` lineales,
escalonados para los switches. Todo lo nuevo son funciones puras en
`SongData.h`, con sus tests en `tests/SongDataTests.cpp`.

- **`writeStretch (existing, range, points, before)`**: reemplaza los puntos
  dentro de `range` por `points`.
  - Hace lo mismo que `commitLanePass`: después de `range.end` la curva vuelve al
    valor que tenía.
  - Se puede reusar `commitLanePass`, que ya tiene tests.
- **`drawnPoints (samples, range, grid, isStepped, steps)`**: convierte un trazo
  en puntos.
  - `samples` son pares (pulso, valor) en el orden en que pasó el dedo.
  - Gana el último valor por celda, se cuantiza a la grilla y se simplifica con
    RDP si la grilla es *Off*.
  - En un control escalonado da dos puntos por cambio.
- **`lineAcross (range, from, to)`**: dos puntos.
- **`movePoint`, `removePoint`, `shiftStretch (points, range, delta)`**: para la
  herramienta *Points*, con límites 0..1 y sin cruzar vecinos.
- **`resetStretch (existing, range, base)`**: *Reset in range*.
- **`stretchChanges (points, range, base, isSwitch)`**: si una curva cambia
  dentro de un tramo, para la marca de los pads.

`Controller` suma:

- `drawLane (slot, key, range, points)`: un paso de deshacer. Crea el carril si
  no existe y lo borra si queda sin puntos.
- `drawVolume (range, points)`.
- `lanesIn (range)`: los carriles que tienen algo en el rango, para los chips.
- Una consulta de dónde suena cada slot en el rango, para la banda de tonos;
  sale de `slotsIn` y `slotAt`.

La UI es un componente nuevo, `CurveEditor` (`app/Source/ui/CurveEditor.{h,cpp}`),
dueño de su barra. `PerformScreen` lo muestra en lugar de `grid`, como hoy hace
con `editor`.

## Fase 2: grabar desde el mod strip o el pedal

Con el editor abierto y el carril enfocado siendo el control del mod strip del
tono, aparece un botón *Rec curve* junto a las herramientas.

- Con la canción sonando dentro del rango, mover el strip o el pedal escribe en
  el carril. Es un pinchazo: entra al tocar el strip y sale al soltarlo, o al fin
  del rango.
- Se usa `Chain::setHeld` y `commitLanePass`, que siguen en el núcleo. Es lo que
  quedó del grabador anterior, limitado a un control y a un rango.
- Con loop, cada vuelta reemplaza la anterior.

## Tests

- **Núcleo**: cada función nueva de arriba, con casos borde:
  - trazos que van y vuelven;
  - grilla *Off*;
  - controles escalonados;
  - rango al final de la canción;
  - un carril vacío que queda sin puntos;
  - continuidad en los bordes del rango.
- **App** (`tests/app/AppTests.cpp`):
  - `drawLane` crea, reemplaza y borra carriles, y deshace en un paso;
  - el volumen dibujado convive con `fadeRange` y `rangeFades`;
  - *Copy* sigue llevándose las curvas dibujadas;
  - mover el rango con `<` y `>` en el editor.
- **Snapshot**: `just snapshot screen=play` con una opción nueva (`--curves`, o
  `--screen curves`) que abre el editor con un rango. Sirve para mirar la
  distribución en Mac y en 844x390.

## Riesgos

- **Costo de rehacer la canción en cada gesto.** `replaceSong` arma un
  `PreparedSong` completo. Las cadenas se reusan (`ChainSource`), así que debería
  ser barato, pero hay que medirlo. Si no alcanza, que el editor cambie solo la
  `CompiledAutomation`, que es un `shared_ptr` aparte.
- **Precisión temporal.** `processSpan` evalúa cada curva una vez por bloque de
  audio, en su primer pulso.
  - Con buffers de 128 a 256 muestras son 3 a 6 ms, de sobra para una corchea.
  - Un escalón cae hasta un buffer tarde.
  - Si se nota en switches a semicorchea, se puede partir el span en los puntos.
  - No hace falta para v1.
- **Header del teléfono.** *Range*, *x*, *Copy* y *Curves* juntos le sacan aún
  más lugar al zoom, que ya se corre cuando hay rango. Hay que verificarlo con
  el snapshot en 844x390.

## Preguntas abiertas

1. **El valor del tono una vez que hay curva.** Hoy, cuando existe una curva,
   mover ese control en el constructor de tonos cambia el valor del tono en la
   biblioteca, que es el que suena antes del primer punto. Pero
   `commitLanePass` copia ese valor como un número fijo al volver después de un
   tramo. Si después se cambia el tono, esos regresos quedan con el valor viejo.
   Opciones:
   - (a) dejarlo así y que la línea punteada lo deje ver;
   - (b) que los tramos sin dibujar vuelvan al valor del tono, lo que agrega
     "huecos" al modelo y cambia el formato;
   - (c) que mover un control automatizado en el constructor ofrezca correr toda
     la curva.
2. **¿Fade in y Fade out siguen en la fila de abajo?** Con el editor podrían
   vivir solo ahí y liberar lugar en el teléfono, pero son atajos rápidos en
   vivo.
3. **¿Se oye mientras se arrastra?** La opción barata es aplicar la curva al
   soltar. La cara es reemplazar la automatización en cada movimiento,
   limitado a ~30 Hz.
4. **¿Hace falta la grilla 1/16?** O tresillos, para canciones en 12/8.
5. **¿Nombre del botón?** *Curves*, *Draw* o *Auto*.
