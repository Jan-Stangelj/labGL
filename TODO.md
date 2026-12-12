Main:
- ~~init/destroy function, window class~~
- ~~uniform buffer~~
- ~~ssbo and ubo editing~~
- ~~basic fly camera~~
- ~~seperate sampler from texture~~
- ~~anisotropy option in sampler~~
- ~~sampler parameter editing~~
- ~~texture2d bindless~~ Not implimented cz renderdoc strait up refuses to launch it if bindless textures are used.
- ~~model loading~~
- ~~cleanup from model loading, abstract it, check all error paths and report them, go thru the whole repo again?~~
- KTX2 support
- scene class
- framebuffer
- compute shaders
- Indirect rendering
- Multi-threaded model loading

Misc (in no order):
- resizable viewport
- ~~include stb as subdirectory~~
- ~~optimized logging~~
- ~~no copy only move in window and move in debugcam~~
- ~~simple stopwatch class~~
- ~~SDL3 error checking~~
- ~~only compile cmake subdirectories if the package isnt found~~ not really optimal cz the package would have to be installed as a dynamic lib dependency when shipping
