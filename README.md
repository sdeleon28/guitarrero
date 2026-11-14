# Divague

A guitar amplifier for iPhone: plug an audio interface into the phone and play.

Three modes, each with two neural captures of a real amplifier, followed by a
tone stack, a speaker cabinet, delay and reverb.

| Mode   | Voicings                                                   |
|--------|------------------------------------------------------------|
| MODERN | 5150 III red channel, raw or with an overdrive in front    |
| BOOGIE | Mark V (IIC+ mode, boosted) or Badlander Rectifier         |
| CLEAN  | Mark V clean channel or a Twin Reverb                      |

## Building

Requires CMake, Ninja, Xcode and [just](https://github.com/casey/just).

    just setup        # fetch submodules
    just test         # unit tests
    just run          # macOS app
    just ios-run      # build Release, install and launch on the connected iPhone

Run `just` for the full list.

## Layout

- `core/` DSP with no framework dependencies (gate, boost, neural amp wrapper, cab, delay, reverb, engine)
- `tests/` unit tests in plain C++
- `app/` JUCE application: audio device, saved settings, interface
- `assets/` amp captures, cabinet impulse responses, icon
- `tools/` scripts that regenerate the processed cabinets and the icon

## Credits

- Amp modelling: [Neural Amp Modeler Core](https://github.com/sdatkinson/NeuralAmpModelerCore) (MIT)
- Captures: community models from [pelennor2170/NAM_models](https://github.com/pelennor2170/NAM_models) (GPL-3.0)
  and the collection at [fnpngn/IR](https://github.com/fnpngn/IR)
- Cabinets: free impulse responses gathered in [fnpngn/IR](https://github.com/fnpngn/IR)
  (Mesa oversized 4x12, ML Sound Lab, Bogren Digital preview pack)

The captures and impulse responses belong to their authors and are bundled for
personal use only. Check their terms before distributing a build.
