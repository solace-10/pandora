// Draws particles as quads facing the camera, in linear HDR. Colors are written premultiplied, with no
// alpha for additive particles, so both blend modes share a pipeline.
#include "/shaders/pandora/globals.wgsl"

@group(1) @binding(0) var sheetSampler: sampler;
@group(1) @binding(1) var sheet: texture_2d<f32>;

const kGlowTightness = 20.0;

struct InstanceInput
{
    @location(0) positionAndSize: vec4f,
    @location(1) stretchAndRotation: vec4f, // xyz: the world space vector that the quad is lengthened along.
    @location(2) color: vec4f,
    @location(3) frame: vec4f // x: frame, y: columns or 0 without a sheet, z: rows, w: 1 if additive.
};

struct VertexOutput
{
    @builtin(position) position: vec4f,
    @location(0) uv: vec2f,
    @location(1) @interpolate(flat) color: vec4f,
    @location(2) @interpolate(flat) frame: vec4f
};

@vertex fn vertexMain(@builtin(vertex_index) vertexIndex: u32, instance: InstanceInput) -> VertexOutput
{
    var corners = array<vec2f, 6>(
        vec2f(-1.0, -1.0), vec2f(1.0, -1.0), vec2f(1.0, 1.0),
        vec2f(-1.0, -1.0), vec2f(1.0, 1.0), vec2f(-1.0, 1.0));
    let corner = corners[vertexIndex];

    let view = uGlobalUniforms.viewMatrix;
    let cameraRight = vec3f(view[0].x, view[1].x, view[2].x);
    let cameraUp = vec3f(view[0].y, view[1].y, view[2].y);
    let halfSize = instance.positionAndSize.w * 0.5;

    // The quad's long axis, on the screen. Without any stretch it is just the rotation.
    let rotation = instance.stretchAndRotation.w;
    let stretch = vec2f(dot(instance.stretchAndRotation.xyz, cameraRight), dot(instance.stretchAndRotation.xyz, cameraUp));
    let stretchLength = length(stretch);
    var axis = vec2f(-sin(rotation), cos(rotation));
    if (stretchLength > 0.0001)
    {
        axis = stretch / stretchLength;
    }
    let offset = vec2f(axis.y, -axis.x) * corner.x * halfSize + axis * corner.y * (halfSize + stretchLength * 0.5);
    let center = instance.positionAndSize.xyz;
    let worldPosition = center + cameraRight * offset.x + cameraUp * offset.y;

    // Only the depth is moved towards the camera, by the particle's radius. Otherwise the flat quad
    // would show a hard edge where it cuts through whatever is exploding.
    let toCamera = uGlobalUniforms.cameraPosition.xyz - center;
    let cameraDistance = max(length(toCamera), 0.0001);
    let depthPosition = worldPosition + toCamera / cameraDistance * min(halfSize, cameraDistance * 0.5);

    let viewProjection = uGlobalUniforms.projectionMatrix * view;
    let depthClip = viewProjection * vec4f(depthPosition, 1.0);

    var out: VertexOutput;
    out.position = viewProjection * vec4f(worldPosition, 1.0);
    out.position.z = depthClip.z / depthClip.w * out.position.w;
    out.uv = vec2f(corner.x, -corner.y) * 0.5 + 0.5;
    out.color = instance.color;
    out.frame = instance.frame;
    return out;
}

fn getSheetUV(uv: vec2f, frame: f32, grid: vec2f) -> vec2f
{
    // Half a texel in from the edges, to keep out of the neighbouring frames.
    let inset = 0.5 * grid / vec2f(textureDimensions(sheet));
    let cell = vec2f(frame % grid.x, floor(frame / grid.x));
    return (cell + clamp(uv, inset, 1.0 - inset)) / grid;
}

@fragment fn fragmentMain(in: VertexOutput) -> @location(0) vec4f
{
    // Blends from each frame into the next, so slow playback doesn't stutter.
    let grid = max(in.frame.yz, vec2f(1.0));
    let frame = floor(in.frame.x);
    let nextFrame = min(frame + 1.0, grid.x * grid.y - 1.0);
    let texel = textureSample(sheet, sheetSampler, getSheetUV(in.uv, frame, grid));
    let nextTexel = textureSample(sheet, sheetSampler, getSheetUV(in.uv, nextFrame, grid));
    var color = mix(texel, nextTexel, fract(in.frame.x)) * in.color;

    if (in.frame.y == 0.0)
    {
        // A bright point in a wide, faint glow, which reaches exactly zero at the quad's edge.
        let p = in.uv * 2.0 - 1.0;
        let distanceSquared = dot(p, p);
        let falloff = max(1.0 - distanceSquared, 0.0);
        color.a *= falloff * falloff / (1.0 + kGlowTightness * distanceSquared);
    }

    let alpha = saturate(color.a);
    return vec4f(color.rgb * alpha, alpha * (1.0 - in.frame.w));
}
