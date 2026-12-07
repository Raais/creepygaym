# [Untitled Creepy Game - \[Work In Progress\]](https://raais.github.io/creepygaym/)

An experimental first-person horror game set in an alpine landscape. This browser build is a work-in-progress preview made with C++20, raylib, GLSL and WebAssembly.

[Play in your browser](https://raais.github.io/creepygaym/)

Use a desktop browser with WebGL 2, a keyboard and a mouse. Click the scene to enter. Add `?motion=off` to the play URL to skip the opening landscape effect.

- WASD — Move
- Mouse — Look around
- Shift — Sprint
- G — Cycle Photoreal V7, Stylized V1 and Raw
- Esc — Release the mouse

## Build and run locally

Install CMake (3.25 or newer), Ninja and Emscripten, and make `emcmake` available on your PATH. Tested with Emscripten 7.0.1.

```sh
./build-web.sh
python3 -m http.server 8080 --bind 127.0.0.1 --directory build/web/public
```

Open [the local preview](http://localhost:8080/). Build dependencies are downloaded by CMake.

## Credits

See [Third-party notices](THIRD_PARTY_NOTICES.txt) for libraries and artwork. Third-party licenses apply to their respective components.

Click the game to start audio. Press **M** to mute or unmute. Use the browser’s **Volume** slider to adjust the mix.
