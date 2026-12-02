# GI Window Room

Run setup.bat from the root of this branch. On first run it generates the
six 4096x4096 base-color, tangent-normal and roughness maps for the room
using Windows PowerShell and System.Drawing. Existing maps are preserved.
If building with CMake directly, run tools/PrepareGIWindowRoom.ps1 once.
No downloads or additional packages are needed for map generation.

Open **File > GI Window Room Demo** in the default project. The room is built
from native cubes; the window is a real opening, deliberately without glass.
The saved camera is framed inside the room. One directional sun illuminates
a warm terracotta floor. Nothing is baked into the textures.

With exposure fixed, compare GI off/on while keeping the camera and sun
fixed. Inspect the shaded wall and block, not only the direct sun patch.
Move the sun until the opening cannot see it, then repeat. A bright fully
occluded corner is evidence to investigate, not an expected result.
The scene does not add volumetric shafts or fix the renderer's sky occlusion.

The renderer's standalone texture path is limited to 4096. The separately
delivered Blender source uses 8192 wall maps and a 4096 floor. Do not copy
an 8K image directly onto a native material slot for this branch.
