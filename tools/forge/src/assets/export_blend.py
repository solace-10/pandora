# Exports a .blend to a .glb. Forge embeds this file and runs it inside Blender (see tool_blend.go):
#   blender --background ... --python <this file> -- <source.blend> <output.glb> <dependencies.json>
#
# Its contents are part of the cache key, so changing an export setting recompiles every model.
import json
import os
import sys

import bpy

source, output, dependencies_path = sys.argv[sys.argv.index("--") + 1:]


def find_dependencies():
    """Lists the external files the exported objects use, relative to the source's directory.

    bpy.utils.blend_paths() isn't used because it also lists files nothing exported needs, such as the
    textures of leftover materials and Blender's own /tmp/copybuffer.blend.
    """
    used_by = {}
    for used, users in bpy.data.user_map().items():
        for user in users:
            used_by.setdefault(user, set()).add(used)

    paths = set()
    seen = set()
    pending = list(bpy.data.objects)
    while pending:
        block = pending.pop()
        if block in seen:
            continue
        seen.add(block)
        pending.extend(used_by.get(block, ()))

        if block.library:
            paths.add(os.path.normpath(bpy.path.abspath(block.library.filepath)))

        # Images, fonts, volumes and caches all keep their file here. Packed ones are in the .blend, and
        # "<builtin>" is Blender's own font.
        path = getattr(block, "filepath", "")
        if path and path != "<builtin>" and not getattr(block, "packed_file", None):
            paths.add(os.path.normpath(bpy.path.abspath(path, library=block.library)))

    # Blender only leaves a missing texture or library out of the export, without an error.
    missing = sorted(path for path in paths if not os.path.isfile(path))
    if missing:
        raise RuntimeError("the .blend uses files that don't exist: " + ", ".join(missing))

    root = os.path.dirname(source)
    return sorted(os.path.relpath(path, root).replace(os.sep, "/") for path in paths)


# Opened from here rather than the command line so that a file which can't be read raises an error.
bpy.ops.wm.open_mainfile(filepath=source, load_ui=False, use_scripts=False)

dependencies = find_dependencies()

result = bpy.ops.export_scene.gltf(
    filepath=output,
    export_format="GLB",
    # Apply modifiers.
    export_apply=True,
    # Custom properties: the engine reads shader parameters from them.
    export_extras=True,
    # The engine doesn't play animations.
    export_animations=False,
)
if result != {"FINISHED"}:
    raise RuntimeError("the glTF exporter didn't finish")

# Written last: Forge takes its absence as a failed export, whatever Blender's exit code says.
with open(dependencies_path, "w", encoding="utf-8") as file:
    json.dump(dependencies, file)
