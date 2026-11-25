---
name: 'RHI'
purpose: 'The GPU abstraction: one interface to command lists, resources and pipeline state over every graphics API.'
status: 'production'
---

## Purpose

RHI is the GPU. It knows how to create resources and submit commands on any platform, and what each shader platform
supports. It has no opinion on how a frame is built or what is drawn; that starts in RenderCore.

## Dependencies

- Below every other rendering module. It must not depend on RenderCore or anything above it.

## Adding new code

- Does it describe or drive the GPU itself? Then it belongs here.
- Does it help write a renderer (passes, shaders, render thread)? Then it belongs in RenderCore.

## See also

- `../RenderCore/README.md` - how to render.
- `../RenderScene/README.md` - what a scene is to the renderer.
- `../Renderer/README.md` - the scene renderer.
