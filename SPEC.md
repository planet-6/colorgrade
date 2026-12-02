# SPEC — FFGL Color Grade plugin za Resolume Arena

Specifikacija za izdelavo enega FFGL 2.x efekt-pluginа za Resolume Arena/Avenue, ki v enem
oknu ponuja to, kar ima Premiere v Lumetri → Basic Correction: white balance, tone in barvo,
z živimi parametri, ki jih je mogoče mapirati na MIDI/OSC med showom.

Ciljna platforma: macOS (Apple Silicon, universal build), Resolume Arena 7.3+.

---

## 0. Zakaj obstaja

Resolume nima celostnega color-correction efekta. Obstoječe možnosti so:
stack native efektov (Levels + Bright.Contrast + Saturation + AddSubtract), ki nima prave
temperature; ali LUT efekt (7.22+), ki je statičen in ga med showom ne moreš nastavljati.
Primarni use-case tega pluginа je **matchanje več live kamer med showom** — torej mora biti
vsak parameter zvezno nastavljiv v realnem času, brez rebuilda in brez pre-bakeanega looka.

---

## 1. Setup projekta

- SDK: `https://github.com/resolume/ffgl`, checkout tag **`v2.2`** (ne master — master lovi
  bugfixe in se lahko zlomi).
- Build: Xcode, projekt v `/build/osx/FFGLPlugins.xcodeproj`.
- Postopek za nov plugin:
  1. V Finderju podvoji mapo `source/plugins/AddSubtract` → preimenuj v `ColorGrade`,
     preimenuj datoteke.
  2. Povleci novo mapo v Xcode projekt, dodaj **nov target**.
  3. V Build Phases novega targeta preveri, da pod *Copy Bundle Resources* ni ničesar,
     in da so pod *Compile Sources* samo nove .cpp datoteke.
  4. Architectures: `arm64` + `x86_64` (universal).
- Izhod: `ColorGrade.bundle` v `/binaries/`.

**Plugin identity** (v `PluginInfo`): 4-znakovna unikatna koda (npr. `"CGRD"`), ime
`"Color Grade"`, tip **Effect**. Koda se ne sme prekrivati z obstoječimi plugini,
sicer Resolume naloži enega in ignorira drugega.

### Build skripta

Napiši `build.sh`, ki naredi vse v enem koraku:

```bash
xcodebuild -project build/osx/FFGLPlugins.xcodeproj -target ColorGrade -configuration Release
rm -rf ~/Documents/Resolume\ Arena/Extra\ Effects/ColorGrade.bundle
cp -R binaries/Release/ColorGrade.bundle ~/Documents/Resolume\ Arena/Extra\ Effects/
xattr -dr com.apple.quarantine ~/Documents/Resolume\ Arena/Extra\ Effects/ColorGrade.bundle
```

**Zadnja vrstica ni opcijska.** Nepodpisan bundle macOS karantenira in Resolume ga naloži
tiho — plugin se preprosto ne pojavi v seznamu efektov, brez kakršnegakoli errorja.
To je daleč najpogostejši razlog za "ne dela".

Resolume je treba po vsakem deployu **restartati** — hot reload ne obstaja.

---

## 2. Parametri

Uporabi `SetParamRange(index, min, max)` za vsak parameter. Brez tega FFGL pošilja vse
normalizirano na 0–1 in Kelvini se v UI-ju prikažejo kot `0.43`.

Uporabi tudi **parameter grupe** (FFGL 2 jih podpira), sicer dobiš v Resolume plosk seznam
12 sliderjev brez strukture.

### Grupa: White Balance

| Parameter | Tip | Range | Default |
|---|---|---|---|
| Temperature | float | 2000 – 12000 (K) | 6500 |
| Tint | float | −100 – +100 | 0 |

### Grupa: Tone

| Parameter | Tip | Range | Default |
|---|---|---|---|
| Exposure | float | −4 – +4 (EV) | 0 |
| Contrast | float | −100 – +100 | 0 |
| Highlights | float | −100 – +100 | 0 |
| Shadows | float | −100 – +100 | 0 |
| Whites | float | −100 – +100 | 0 |
| Blacks | float | −100 – +100 | 0 |

### Grupa: Color

| Parameter | Tip | Range | Default |
|---|---|---|---|
| Vibrance | float | −100 – +100 | 0 |
| Saturation | float | 0 – 200 (%) | 100 |

### Grupa: Output

| Parameter | Tip | Range | Default |
|---|---|---|---|
| Mix | float | 0 – 100 (%) | 100 |
| Dither | boolean | — | on |
| Bypass | boolean | — | off |

Shranjevanje presetov, MIDI/OSC mapping in animacijo parametrov naredi Resolume sam —
v pluginu za to ni treba implementirati ničesar.

---

## 3. Barvni pipeline

Vrstni red je bistven. Če je narobe, rezultat izgleda "digitalno" in ne kot grade.

```
sample → un-premultiply → sRGB→linear → white balance (3×3) → exposure →
contrast (pivot 0.18) → blacks/shadows/highlights/whites → vibrance →
saturation → linear→sRGB → dither → mix z originalom → re-premultiply
```

### 3.1 Alpha

Resolume dela s **premultiplied alpha**. Pred barvnimi operacijami je treba deliti z alfo,
po njih pa spet množiti:

```glsl
vec4 src = texture2D(inputTexture, uv);
vec3 c = src.a > 0.0 ? src.rgb / src.a : src.rgb;
// ... grade ...
gl_FragColor = vec4(c * src.a, src.a);
```

Brez tega se robovi keyanih ali fadeanih layerjev pri dvigu exposure obarvajo.

### 3.2 sRGB ↔ linear

Vse tonske operacije se izvajajo v linearnem prostoru. Uporabi pravo sRGB transfer funkcijo
(z linearnim segmentom pod 0.04045), ne `pow(x, 2.2)` — razlika je vidna v sencah, ki so
pri IMAG-u kritične.

### 3.3 White balance — izračun na CPU

To je edini del, ki se ne izvaja v shaderju. Ob spremembi parametra izračunaj **3×3 matriko**
in jo pošlji kot `uniform mat3 uWhiteBalance`.

Postopek:

1. **Kelvin → xy** po Kim et al. kubični aproksimaciji Planckove krivulje:

   za 1667 K ≤ T ≤ 4000 K:
   ```
   x = -0.2661239e9/T³ - 0.2343589e6/T² + 0.8776956e3/T + 0.179910
   ```
   za 4000 K < T ≤ 25000 K:
   ```
   x = -3.0258469e9/T³ + 2.1070379e6/T² + 0.2226347e3/T + 0.240390
   ```
   in ustrezna kubična funkcija za `y` glede na interval (1667–2222, 2222–4000, 4000–25000).

2. **Tint**: pretvori xy → CIE 1960 uv, premakni vzdolž normale na Planckovo krivuljo
   (green ↔ magenta), pretvori nazaj v xy. Skala reda `±0.05` v `v` za polni obseg
   parametra; kalibriraj tako, da ±100 daje podoben premik kot Lumetri.

3. **xy → XYZ** pri Y = 1.

4. **Chromatic adaptation po CAT02**:
   ```
   M_CAT02 = [ 0.7328  0.4296 -0.1624
              -0.7036  1.6975  0.0061
               0.0030  0.0136  0.9834 ]

   LMS_src = M_CAT02 · XYZ_white(T, tint)
   LMS_dst = M_CAT02 · XYZ_D65
   D       = diag(LMS_dst / LMS_src)
   M_adapt = M_CAT02⁻¹ · D · M_CAT02
   ```

5. **Končna matrika**:
   ```
   uWhiteBalance = XYZ_to_linsRGB · M_adapt · linsRGB_to_XYZ
   ```

**Smer konvencije:** adaptiramo *iz* bele točke pri T *v* D65. Posledica: nižji Temperature
(npr. 3200) sliko pomodri, višji (npr. 8000) jo pogreje — enako kot Lumetri in Lightroom.
Pri T = 6500 in Tint = 0 mora biti matrika točno identiteta (preveri z unit testom).

> **Ne dovoli poenostavitve** tipa "pomnoži R z 1.1 in B z 0.9". To je tisto, kar dela
> AddSubtract, in izgleda poceni — sivine se premaknejo, saturirane barve pa ne sledijo.

### 3.4 Tone — skica shaderja

```glsl
// vhod: linearni RGB po white balance
vec3 c = uWhiteBalance * linear;

// --- exposure ---
c *= exp2(uExposure);

// --- contrast okrog middle grey ---
float k = exp2(uContrast / 100.0);      // -100..100  ->  0.5x .. 2x
c = 0.18 * pow(max(c / 0.18, 1e-5), vec3(k));

// --- zone masks (na gamma-kodirani luminanci, da so perceptualne) ---
float L    = dot(c, vec3(0.2126, 0.7152, 0.0722));
float Lg   = pow(max(L, 0.0), 1.0 / 2.2);

float mBlk = 1.0 - smoothstep(0.00, 0.25, Lg);
float mShd = 1.0 - smoothstep(0.05, 0.60, Lg);
float mHil =       smoothstep(0.40, 0.95, Lg);
float mWht =       smoothstep(0.75, 1.00, Lg);

// vsaka cona kot lokalni exposure -> hue ostane stabilen
c *= exp2(uBlacks     / 100.0 * mBlk);
c *= exp2(uShadows    / 100.0 * mShd);
c *= exp2(uHighlights / 100.0 * mHil);
c *= exp2(uWhites     / 100.0 * mWht);
```

Maske se **morajo prekrivati** (glej prekrivajoče se meje zgoraj) — z ostrimi mejami
dobiš vidne prehode na obrazih in dimu. Če se med testiranjem pokažejo halo artefakti,
razširi prehode, ne oži jih.

Zone kot lokalni exposure (množenje) namesto kot dodajanje ohranja barvni odtenek —
pri dodajanju ti dvig senc zbledi barve v sivo.

### 3.5 Vibrance in saturation

```glsl
float mx  = max(max(c.r, c.g), c.b);
float mn  = min(min(c.r, c.g), c.b);
float sat = (mx > 1e-5) ? (mx - mn) / mx : 0.0;

// vibrance: manj nasičeni pixli dobijo več
float vb = uVibrance / 100.0 * (1.0 - sat);
c = mix(vec3(L), c, 1.0 + vb);

// saturation: globalno
c = mix(vec3(L), c, uSaturation / 100.0);
```

`L` preračunaj po vibrance koraku na novo, preden greš v saturation.

### 3.6 Dither

Resolume dela z 8-bitnimi teksturami. Brez ditheringa dobiš banding na gradientih, dimu in
nebu takoj, ko kaj dvigneš — to je isti problem, ki ga ljudje poročajo pri LUT efektu.

Uporabi **triangular PDF noise** (razlika dveh uniformnih vzorcev), amplituda ±0.5 LSB,
apliciran **po** pretvorbi nazaj v sRGB:

```glsl
float r1 = hash(gl_FragCoord.xy);
float r2 = hash(gl_FragCoord.xy + 17.0);
c += (r1 - r2) / 255.0;
```

Če je viden statični vzorec, uporabi blue-noise teksturo namesto hash funkcije.

### 3.7 Mix in bypass

```glsl
c = mix(originalSrgb, c, uMix / 100.0);
```

Bypass mora vrniti **bit-točno** vhodno teksturo (vključno brez ditheringa) — to je
pomembno za A/B primerjavo med showom.

---

## 4. Tehnične pasti

- **MaxCoords.** FFGL lahko poda teksturo, večjo od dejanske slike. Texture koordinate
  je treba skalirati z `maxCoords` — SDK ima za to helper, uporabi njega, ne pisati svojega.
  Simptom, če je narobe: slika stisnjena v kot, ostalo črno.
- **GL state hygiene.** Plugin mora pustiti OpenGL state tak, kot ga je našel (shader program,
  bound texture, blend state). Drugače razbije efekte za sabo v verigi — to se pokaže šele,
  ko je plugin drugi ali tretji v stacku.
- **`FFGLShader` wrapper** iz SDK-ja za compile/link, ne ročno.
- **Preračun WB matrike** samo ob spremembi parametra, ne vsak frame.
- **Clamp** negativnih vrednosti pred `pow()` — sicer NaN in črni pixli.
- Plugin mora delati na **clip, layer, group in composition** nivoju. Testiraj vse štiri.

---

## 5. Testiranje

### 5.1 Referenčni model

Napiši Python implementacijo istega pipeline-a (numpy) in primerjaj s shaderjem na
sintetičnih vzorcih. Toleranca: 1/255 na 8-bitnem izhodu.

Test vzorci:
- grey ramp 0 → 1 (preveri banding in monotonost)
- ColorChecker patchi (24 barv)
- saturirani primarji in sekundarji
- slika s prosojnostjo (preveri premultiply)

### 5.2 Unit testi, ki morajo biti zeleni

- `T = 6500, tint = 0` → WB matrika je identiteta (±1e-6)
- vsi parametri na default → izhod == vhod (bit-točno)
- `Bypass = on` → izhod == vhod (bit-točno)
- `Mix = 0` → izhod == vhod
- noben parameter v celotnem obsegu ne proizvede NaN ali negativnih vrednosti
- monotonost: dvig Exposure nikoli ne zniža luminance nobenega pixla

### 5.3 Perceptualna validacija

En still iz dejanske kamere, isti grade narejen v DaVinci Resolve in v pluginu, primerjava
na vectorscope in parade. Če se temperatura razhaja, je krivec skoraj vedno chromatic
adaptation matrika ali pozabljena gamma pretvorba — preveri po tem vrstnem redu.

---

## 6. Vrstni red dela

| Milestone | Vsebina | Kriterij |
|---|---|---|
| M0 | Skeleton, ki se naloži v Resolume, passthrough | efekt vidiš v seznamu, slika gre skozi nespremenjena |
| M1 | Exposure, Contrast, Saturation + sRGB/linear + alpha | ujema se s Python referenco |
| M2 | White balance (CPU matrika + shader) | identiteta pri 6500 K, ujema se z Resolve |
| M3 | Blacks / Shadows / Highlights / Whites | brez halo artefaktov na testnem materialu |
| M4 | Vibrance, Dither, Mix, Bypass, parameter grupe | brez bandinga na grey rampu |
| M5 | Test suite, build skripta, README | vsi testi zeleni |

Po vsakem milestone-u deploy v Resolume in vizualna preveritev — ne pisati vsega naenkrat
in šele na koncu testirati v hostu.

---

## 7. Izven obsega

- LUT loading (Resolume ima od 7.22 lasten LUT efekt)
- Curves, HSL secondaries, color wheels (morda kasneje kot ločen plugin)
- Windows build (lahko pride kasneje, koda naj ostane portabilna)
- Code signing / notarizacija (za lastno uporabo zadošča `xattr`)
