---
name: 'RenderCore'
purpose: 'The toolkit for writing a renderer, with no opinion on what gets rendered.'
status: 'production'
status_remark: 'under active modularization: scene types are moving out'
---

## Purpose

RenderCore is how to render. Anything that draws uses it: the scene renderer, UI, media, plugins with their own
passes. The membership test is that the code is useful to a renderer that has no scene.

- Render thread: the thread, render commands, fences, deferred cleanup.
- Render graph: passes, transient resources, scheduling and execution.
- Shader runtime: shader types and permutations, parameter structs, uniform buffers, the global shader map,
  vertex factory types, the shader code library and pipeline cache.
- Resources: render resources (including the texture resource base), the render target pool, global fallback
  textures, static states.
- Small generic passes: clear, copy, resolve, generate mips, draw rectangle.

## Where we are going

- Scene types (scene data, primitive and light ids, GBuffer info, distance field support) move to RenderScene.

## Dependencies

- RHI. It must not depend on RenderScene, Renderer or Engine.

## Adding new code

- Does it name anything in a scene (view, primitive, light, mesh)? Then it belongs in RenderScene.

## See also

- `../RHI/README.md` - the GPU.
- `../RenderScene/README.md` - what a scene is to the renderer.
- `../Renderer/README.md` - the scene renderer.
- `../ShaderCompiling` - compiles the shaders declared here and above.
