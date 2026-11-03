// Copyright Epic Games, Inc. All Rights Reserved.
// ue59 web-6: typed buffer views of formats narrower than 32 bits per component.
//
// WebGPU has no typed buffers: ShaderFormatWGSL turns Buffer<T> / RWBuffer<T> into structured buffers of T, so a shader reads
// every component as a 32-bit word. A view of a narrower format (R8G8B8A8_SNORM mesh tangents, FloatRGBA colours, R16F) read
// the packed bytes as floats: garbage (the desktop tier's GPU skin cache made Third Person's character black).
// Such a view binds the buffer's expanded twin instead: one 32-bit word per component, filled from the packed bytes by a
// compute pass whenever the CPU wrote the buffer since the last fill. Typed UAVs of the same format write the twin, so
// writers and readers through typed views agree (the skin cache's output tangents). Not covered: GPU copies into the packed
// buffer and readbacks of a twin's writes (they see the packed bytes), non-zero clears of a twin.

#include "WebGPUPrivate.h"
#include "WebGPUBindGroups.h"

namespace UE::WebGPU
{
namespace
{
	enum class EPacked : uint32
	{
		None = 0, RGBA8Unorm, BGRA8Unorm, RGBA8Snorm, RGBA8Uint, R8Unorm, R8Uint, RG8Unorm,
		R16Float, RG16Float, RGBA16Float, R16Uint, R16Sint, RG16Uint, RG16Sint, RGBA16Uint, RGBA16Sint, RGBA16Snorm,
		RGBA16Unorm, RG16Unorm, R16Unorm,
	};

	EPacked PackedKind(EPixelFormat Format)
	{
		switch (Format)
		{
		case PF_R8G8B8A8: return EPacked::RGBA8Unorm;
		case PF_B8G8R8A8: return EPacked::BGRA8Unorm;
		case PF_R8G8B8A8_SNORM: return EPacked::RGBA8Snorm;
		case PF_R8G8B8A8_UINT: return EPacked::RGBA8Uint;
		case PF_G8: case PF_R8: case PF_L8: case PF_A8: return EPacked::R8Unorm;
		case PF_R8_UINT: return EPacked::R8Uint;
		case PF_R8G8: return EPacked::RG8Unorm;
		case PF_R16F: case PF_R16F_FILTER: return EPacked::R16Float;
		case PF_G16R16F: case PF_G16R16F_FILTER: return EPacked::RG16Float;
		case PF_FloatRGBA: return EPacked::RGBA16Float;
		case PF_R16_UINT: return EPacked::R16Uint;
		case PF_R16_SINT: return EPacked::R16Sint;
		case PF_R16G16_UINT: return EPacked::RG16Uint;
		case PF_R16G16_SINT: return EPacked::RG16Sint;
		case PF_R16G16B16A16_UINT: return EPacked::RGBA16Uint;
		case PF_R16G16B16A16_SINT: return EPacked::RGBA16Sint;
		case PF_R16G16B16A16_SNORM: return EPacked::RGBA16Snorm;
		case PF_A16B16G16R16: case PF_R16G16B16A16_UNORM: return EPacked::RGBA16Unorm;
		case PF_G16R16: return EPacked::RG16Unorm;
		case PF_G16: return EPacked::R16Unorm;
		default: return EPacked::None;
		}
	}

	// One invocation per element: decodes element i of the packed words into NumComponents 32-bit words
	const char* ExpandWGSL = R"WGSL(
struct Params { count: u32, kind: u32, comps: u32, srcWord: u32, rowElems: u32, pad0: u32, pad1: u32, pad2: u32 }
@group(0) @binding(0) var<storage, read> src: array<u32>;
@group(0) @binding(1) var<storage, read_write> dst: array<u32>;
@group(0) @binding(2) var<uniform> p: Params;

fn w(i: u32) -> u32 { return src[p.srcWord + i]; }
fn byteAt(i: u32) -> u32 { return extractBits(w(i / 4u), (i % 4u) * 8u, 8u); }
fn halfAt(i: u32) -> u32 { return extractBits(w(i / 2u), (i % 2u) * 16u, 16u); }
fn sext16(v: u32) -> i32 { return bitcast<i32>(v << 16u) >> 16u; }
fn unorm16(v: u32) -> f32 { return f32(v) / 65535.0; }
fn snorm16(v: u32) -> f32 { return max(f32(sext16(v)) / 32767.0, -1.0); }
fn f16(v: u32) -> f32 { return unpack2x16float(v).x; }

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) id: vec3<u32>) {
	let i = id.y * p.rowElems + id.x;
	if (i >= p.count) { return; }
	var o = vec4<u32>(0u);
	switch p.kind {
		case 1u: { o = bitcast<vec4<u32>>(unpack4x8unorm(w(i))); }
		case 2u: { o = bitcast<vec4<u32>>(unpack4x8unorm(w(i)).zyxw); }
		case 3u: { o = bitcast<vec4<u32>>(unpack4x8snorm(w(i))); }
		case 4u: { let v = w(i); o = vec4<u32>(extractBits(v, 0u, 8u), extractBits(v, 8u, 8u), extractBits(v, 16u, 8u), extractBits(v, 24u, 8u)); }
		case 5u: { o.x = bitcast<u32>(f32(byteAt(i)) / 255.0); }
		case 6u: { o.x = byteAt(i); }
		case 7u: { let v = halfAt(i); o = vec4<u32>(bitcast<u32>(f32(extractBits(v, 0u, 8u)) / 255.0), bitcast<u32>(f32(extractBits(v, 8u, 8u)) / 255.0), 0u, 0u); }
		case 8u: { o.x = bitcast<u32>(f16(halfAt(i))); }
		case 9u: { o = vec4<u32>(bitcast<vec2<u32>>(unpack2x16float(w(i))), 0u, 0u); }
		case 10u: { o = bitcast<vec4<u32>>(vec4<f32>(unpack2x16float(w(2u * i)), unpack2x16float(w(2u * i + 1u)))); }
		case 11u: { o.x = halfAt(i); }
		case 12u: { o.x = bitcast<u32>(sext16(halfAt(i))); }
		case 13u: { let v = w(i); o = vec4<u32>(extractBits(v, 0u, 16u), extractBits(v, 16u, 16u), 0u, 0u); }
		case 14u: { let v = w(i); o = vec4<u32>(bitcast<u32>(sext16(v & 0xffffu)), bitcast<u32>(sext16(v >> 16u)), 0u, 0u); }
		case 15u: { let a = w(2u * i); let b = w(2u * i + 1u); o = vec4<u32>(a & 0xffffu, a >> 16u, b & 0xffffu, b >> 16u); }
		case 16u: { let a = w(2u * i); let b = w(2u * i + 1u); o = bitcast<vec4<u32>>(vec4<i32>(sext16(a & 0xffffu), sext16(a >> 16u), sext16(b & 0xffffu), sext16(b >> 16u))); }
		case 17u: { let a = w(2u * i); let b = w(2u * i + 1u); o = bitcast<vec4<u32>>(vec4<f32>(snorm16(a & 0xffffu), snorm16(a >> 16u), snorm16(b & 0xffffu), snorm16(b >> 16u))); }
		case 18u: { o = bitcast<vec4<u32>>(vec4<f32>(unpack2x16unorm(w(2u * i)), unpack2x16unorm(w(2u * i + 1u)))); }
		case 19u: { o = bitcast<vec4<u32>>(vec4<f32>(unpack2x16unorm(w(i)), 0.0, 0.0)); }
		case 20u: { o.x = bitcast<u32>(unorm16(halfAt(i))); }
		default: { }
	}
	for (var c = 0u; c < p.comps; c++) { dst[i * p.comps + c] = o[c]; }
}
)WGSL";


	// The reverse, after a dispatch wrote a twin through a typed UAV: the packed buffer gets the twin's values, so a reader of
	// the packed bytes (a vertex stream: the skin cache's output tangents are the passthrough vertex factory's tangent stream)
	// sees them. One invocation per packed word (formats with several elements per word) or per element (the others)
	const char* PackWGSL = R"WGSL(
struct Params { count: u32, kind: u32, comps: u32, dstWord: u32, rowElems: u32, elems: u32, pad1: u32, pad2: u32 }
@group(0) @binding(0) var<storage, read> src: array<u32>;
@group(0) @binding(1) var<storage, read_write> dst: array<u32>;
@group(0) @binding(2) var<uniform> p: Params;

fn f(e: u32, c: u32) -> f32 { if (e >= p.elems) { return 0.0; } return bitcast<f32>(src[e * p.comps + c]); }
fn u(e: u32, c: u32) -> u32 { if (e >= p.elems) { return 0u; } return src[e * p.comps + c]; }
fn v4(e: u32) -> vec4<f32> { return vec4<f32>(f(e, 0u), f(e, 1u), f(e, 2u), f(e, 3u)); }
fn un8(x: f32) -> u32 { return u32(round(clamp(x, 0.0, 1.0) * 255.0)); }
fn un16(x: f32) -> u32 { return u32(round(clamp(x, 0.0, 1.0) * 65535.0)); }
fn sn16(x: f32) -> u32 { return bitcast<u32>(i32(round(clamp(x, -1.0, 1.0) * 32767.0))) & 0xffffu; }
fn h(x: f32) -> u32 { return pack2x16float(vec2<f32>(x, 0.0)) & 0xffffu; }
fn put(j: u32, v: u32) { dst[p.dstWord + j] = v; }

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) id: vec3<u32>) {
	let j = id.y * p.rowElems + id.x;
	if (j >= p.count) { return; }
	switch p.kind {
		case 1u: { put(j, pack4x8unorm(v4(j))); }
		case 2u: { put(j, pack4x8unorm(v4(j).zyxw)); }
		case 3u: { put(j, pack4x8snorm(v4(j))); }
		case 4u: { put(j, (u(j, 0u) & 0xffu) | ((u(j, 1u) & 0xffu) << 8u) | ((u(j, 2u) & 0xffu) << 16u) | ((u(j, 3u) & 0xffu) << 24u)); }
		case 5u: { put(j, un8(f(4u * j, 0u)) | (un8(f(4u * j + 1u, 0u)) << 8u) | (un8(f(4u * j + 2u, 0u)) << 16u) | (un8(f(4u * j + 3u, 0u)) << 24u)); }
		case 6u: { put(j, (u(4u * j, 0u) & 0xffu) | ((u(4u * j + 1u, 0u) & 0xffu) << 8u) | ((u(4u * j + 2u, 0u) & 0xffu) << 16u) | ((u(4u * j + 3u, 0u) & 0xffu) << 24u)); }
		case 7u: { put(j, un8(f(2u * j, 0u)) | (un8(f(2u * j, 1u)) << 8u) | (un8(f(2u * j + 1u, 0u)) << 16u) | (un8(f(2u * j + 1u, 1u)) << 24u)); }
		case 8u: { put(j, h(f(2u * j, 0u)) | (h(f(2u * j + 1u, 0u)) << 16u)); }
		case 9u: { put(j, pack2x16float(vec2<f32>(f(j, 0u), f(j, 1u)))); }
		case 10u: { put(2u * j, pack2x16float(vec2<f32>(f(j, 0u), f(j, 1u)))); put(2u * j + 1u, pack2x16float(vec2<f32>(f(j, 2u), f(j, 3u)))); }
		case 11u, 12u: { put(j, (u(2u * j, 0u) & 0xffffu) | ((u(2u * j + 1u, 0u) & 0xffffu) << 16u)); }
		case 13u, 14u: { put(j, (u(j, 0u) & 0xffffu) | ((u(j, 1u) & 0xffffu) << 16u)); }
		case 15u, 16u: { put(2u * j, (u(j, 0u) & 0xffffu) | ((u(j, 1u) & 0xffffu) << 16u)); put(2u * j + 1u, (u(j, 2u) & 0xffffu) | ((u(j, 3u) & 0xffffu) << 16u)); }
		case 17u: { put(2u * j, sn16(f(j, 0u)) | (sn16(f(j, 1u)) << 16u)); put(2u * j + 1u, sn16(f(j, 2u)) | (sn16(f(j, 3u)) << 16u)); }
		case 18u: { put(2u * j, un16(f(j, 0u)) | (un16(f(j, 1u)) << 16u)); put(2u * j + 1u, un16(f(j, 2u)) | (un16(f(j, 3u)) << 16u)); }
		case 19u: { put(j, un16(f(j, 0u)) | (un16(f(j, 1u)) << 16u)); }
		case 20u: { put(j, un16(f(2u * j, 0u)) | (un16(f(2u * j + 1u, 0u)) << 16u)); }
		default: { }
	}
}
)WGSL";

	struct FExpander
	{
		WGPUComputePipeline Pipeline = nullptr;
		WGPUBindGroupLayout Layout = nullptr;
		WGPUBuffer Params = nullptr;
		WGPUComputePipeline PackPipeline = nullptr;
		WGPUBindGroupLayout PackLayout = nullptr;
	};

	WGPUComputePipeline MakePipeline(const char* Source, const char* Label, WGPUBindGroupLayout& OutLayout)
	{
		WGPUShaderSourceWGSL Code = WGPU_SHADER_SOURCE_WGSL_INIT;
		Code.code = WebGPUString(Source);
		WGPUShaderModuleDescriptor ModuleDesc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
		ModuleDesc.nextInChain = &Code.chain;
		WGPUShaderModule Module = wgpuDeviceCreateShaderModule(GWebGPU.Device, &ModuleDesc);
		WGPUComputePipelineDescriptor Desc = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
		Desc.label = WebGPUString(Label);
		Desc.compute.module = Module;
		Desc.compute.entryPoint = WebGPUString("main");
		WGPUComputePipeline Pipeline = wgpuDeviceCreateComputePipeline(GWebGPU.Device, &Desc);
		OutLayout = wgpuComputePipelineGetBindGroupLayout(Pipeline, 0);
		wgpuShaderModuleRelease(Module);
		return Pipeline;
	}

	FExpander& Expander()
	{
		static FExpander E;
		if (!E.Pipeline)
		{
			E.Pipeline = MakePipeline(ExpandWGSL, "UE59TypedBufferExpand", E.Layout);
			E.PackPipeline = MakePipeline(PackWGSL, "UE59TypedBufferPack", E.PackLayout);
			WGPUBufferDescriptor ParamsDesc = WGPU_BUFFER_DESCRIPTOR_INIT;
			ParamsDesc.label = WebGPUString("UE59TypedBufferExpandParams");
			ParamsDesc.size = 32;
			ParamsDesc.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
			E.Params = wgpuDeviceCreateBuffer(GWebGPU.Device, &ParamsDesc);
		}
		return E;
	}

	/** Fills Buffer's twin from its packed bytes in a command buffer of its own, submitted now: after every queue write so far
	 *  (the uploads) and before the command buffer being recorded (the draws and dispatches that read the twin). web-11: with
	 *  InEncoder (no pass open), recorded there instead, after an in-order upload */
	void Expand(FWebGPUBuffer* Buffer, EPacked Kind, uint32 Comps, uint32 BlockBytes, WGPUCommandEncoder InEncoder = nullptr)
	{
		const uint64 Base = Buffer->bArena ? Buffer->ArenaOffset : 0;
		const uint64 BoundStart = Base & ~uint64(255);
		const uint64 PackedBytes = Align(uint64(Buffer->GetSize()), 4);
		const uint32 Count = uint32(uint64(Buffer->GetSize()) / BlockBytes);
		if (Count == 0)
		{
			return;
		}
		FExpander& E = Expander();
		const uint32 RowElems = 64 * 65535;
		const uint32 Params[8] = { Count, uint32(Kind), Comps, uint32((Base - BoundStart) / 4), RowElems, 0, 0, 0 };
		WGPUBuffer ParamsBuffer = E.Params;
		if (InEncoder)
		{
			// in the encoder's order: a parameter buffer of its own (a queue write to the shared one would land first)
			WGPUBufferDescriptor ParamsDesc = WGPU_BUFFER_DESCRIPTOR_INIT;
			ParamsDesc.size = 32;
			ParamsDesc.usage = WGPUBufferUsage_Uniform;
			ParamsDesc.mappedAtCreation = true;
			ParamsBuffer = wgpuDeviceCreateBuffer(GWebGPU.Device, &ParamsDesc);
			FMemory::Memcpy(wgpuBufferGetMappedRange(ParamsBuffer, 0, 32), Params, sizeof(Params));
			wgpuBufferUnmap(ParamsBuffer);
		}
		else
		{
			wgpuQueueWriteBuffer(GWebGPU.Queue, E.Params, 0, Params, sizeof(Params));
		}
		WGPUBindGroupEntry Entries[3] = { WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT };
		Entries[0].binding = 0; Entries[0].buffer = Buffer->Buffer; Entries[0].offset = BoundStart; Entries[0].size = Align(Base - BoundStart + PackedBytes, 4);
		Entries[1].binding = 1; Entries[1].buffer = Buffer->Expanded; Entries[1].offset = 0; Entries[1].size = Buffer->ExpandedSize;
		Entries[2].binding = 2; Entries[2].buffer = ParamsBuffer; Entries[2].offset = 0; Entries[2].size = 32;
		WGPUBindGroupDescriptor GroupDesc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
		GroupDesc.layout = E.Layout;
		GroupDesc.entryCount = 3;
		GroupDesc.entries = Entries;
		WGPUBindGroup Group = wgpuDeviceCreateBindGroup(GWebGPU.Device, &GroupDesc);
		WGPUCommandEncoder Encoder = InEncoder ? InEncoder : wgpuDeviceCreateCommandEncoder(GWebGPU.Device, nullptr);
		WGPUComputePassEncoder Pass = wgpuCommandEncoderBeginComputePass(Encoder, nullptr);
		wgpuComputePassEncoderSetPipeline(Pass, E.Pipeline);
		wgpuComputePassEncoderSetBindGroup(Pass, 0, Group, 0, nullptr);
		const uint32 Groups = (Count + 63) / 64;
		wgpuComputePassEncoderDispatchWorkgroups(Pass, FMath::Min<uint32>(Groups, 65535), (Count + RowElems - 1) / RowElems, 1);
		wgpuComputePassEncoderEnd(Pass);
		wgpuComputePassEncoderRelease(Pass);
		if (!InEncoder)
		{
			WGPUCommandBuffer Commands = wgpuCommandEncoderFinish(Encoder, nullptr);
			wgpuQueueSubmit(GWebGPU.Queue, 1, &Commands);
			wgpuCommandBufferRelease(Commands);
			wgpuCommandEncoderRelease(Encoder);
		}
		else
		{
			wgpuBufferRelease(ParamsBuffer);   // the encoder keeps it until the pass ran
		}
		wgpuBindGroupRelease(Group);
	}
}

bool WebGPUExpandedTypedView(FWebGPUBuffer* Buffer, EPixelFormat Format, uint64 OffsetInBytes, uint64 SizeInBytes,
	WGPUBuffer& OutBuffer, uint64& OutOffset, uint64& OutSize)
{
	const EPacked Kind = PackedKind(Format);
	if (Kind == EPacked::None || !Buffer || !Buffer->Buffer)
	{
		return false;
	}
	const uint32 BlockBytes = GPixelFormats[Format].BlockBytes;
	const uint32 Comps = GPixelFormats[Format].NumComponents;
	const uint64 Count = uint64(Buffer->GetSize()) / BlockBytes;
	const uint64 Needed = FMath::Max<uint64>(Count * Comps * 4, 16);
	if (Needed > GWebGPU.Limits.maxStorageBufferBindingSize)
	{
		static int32 Logged = 0;
		if (Logged++ < 8)
		{
			UE_LOGF(LogWebGPU, Warning, "Typed view of %ls on %ls: its expanded size %llu exceeds the storage binding limit; read as 32-bit words",
				GPixelFormats[Format].Name, *Buffer->GetName().ToString(), (unsigned long long)Needed);
		}
		return false;
	}
	if (Buffer->Expanded && (Buffer->ExpandedFormat != uint8(Format) || Buffer->ExpandedSize < Needed))
	{
		ForgetBindGroupsUsing(Buffer->Expanded);
		WebGPUDeferDestroy(Buffer->Expanded);
		Buffer->Expanded = nullptr;
	}
	if (!Buffer->Expanded)
	{
		WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
		const FAnsiString Label(TCHAR_TO_ANSI(*(Buffer->GetName().ToString() + TEXT(" (expanded)"))));
		Desc.label = WebGPUString(*Label);
		Desc.size = Needed;
		Desc.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
		Buffer->Expanded = wgpuDeviceCreateBuffer(GWebGPU.Device, &Desc);
		Buffer->ExpandedSize = Needed;
		Buffer->ExpandedFormat = uint8(Format);
		Buffer->ExpandedGeneration = Buffer->WriteGeneration - 1;
		static int32 Logged = 0;
		if (Logged++ < 16)
		{
			UE_LOGF(LogWebGPU, Display, "Typed view of %ls on %ls reads an expanded copy (%llu -> %llu bytes; WebGPU has no typed buffers)",
				GPixelFormats[Format].Name, *Buffer->GetName().ToString(), (unsigned long long)Buffer->GetSize(), (unsigned long long)Needed);
		}
	}
	if (Buffer->ExpandedGeneration != Buffer->WriteGeneration)
	{
		Expand(Buffer, Kind, Comps, BlockBytes);
		Buffer->ExpandedGeneration = Buffer->WriteGeneration;
	}
	const uint64 Stride = uint64(Comps) * 4;
	OutBuffer = Buffer->Expanded;
	OutOffset = OffsetInBytes / BlockBytes * Stride;
	OutSize = FMath::Min<uint64>(FMath::Max<uint64>(SizeInBytes / BlockBytes * Stride, 16), Buffer->ExpandedSize - FMath::Min(OutOffset, Buffer->ExpandedSize));
	return true;
}

namespace
{
	struct FTwinWrite { TRefCountPtr<FWebGPUBuffer> Buffer; EPixelFormat Format; };
	TArray<FTwinWrite> GTwinWrites;   // executor
}

void WebGPUNoteTwinWrite(FWebGPUBuffer* Buffer, EPixelFormat Format)
{
	for (const FTwinWrite& Write : GTwinWrites)
	{
		if (Write.Buffer.GetReference() == Buffer && Write.Format == Format)
		{
			return;
		}
	}
	GTwinWrites.Add({ TRefCountPtr<FWebGPUBuffer>(Buffer), Format });
}

bool WebGPUHasTwinWrites()
{
	return !GTwinWrites.IsEmpty();
}

void WebGPUPackTwinWrites(WGPUCommandEncoder Encoder)
{
	if (GTwinWrites.IsEmpty() || !Encoder)
	{
		GTwinWrites.Reset();
		return;
	}
	FExpander& E = Expander();
	WGPUComputePassDescriptor PassDesc = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
	PassDesc.label = WebGPUString("UE59TypedBufferPack");
	WGPUComputePassEncoder Pass = wgpuCommandEncoderBeginComputePass(Encoder, &PassDesc);
	wgpuComputePassEncoderSetPipeline(Pass, E.PackPipeline);
	for (const FTwinWrite& Write : GTwinWrites)
	{
		FWebGPUBuffer* Buffer = Write.Buffer.GetReference();
		const EPacked Kind = PackedKind(Write.Format);
		if (!Buffer->Expanded || Buffer->ExpandedFormat != uint8(Write.Format) || Kind == EPacked::None || !Buffer->Buffer)
		{
			continue;
		}
		const uint32 BlockBytes = GPixelFormats[Write.Format].BlockBytes;
		const uint32 Comps = GPixelFormats[Write.Format].NumComponents;
		const uint32 Elems = uint32(uint64(Buffer->GetSize()) / BlockBytes);
		const uint32 Words = uint32(Align(uint64(Buffer->GetSize()), 4) / 4);
		// several elements per packed word (8-bit and single 16-bit formats): one invocation per word, else per element
		const uint32 Count = BlockBytes < 4 ? Words : Elems;
		if (Count == 0)
		{
			continue;
		}
		const uint64 Base = Buffer->bArena ? Buffer->ArenaOffset : 0;
		const uint64 BoundStart = Base & ~uint64(255);
		const uint32 RowElems = 64 * 65535;
		WGPUBufferDescriptor ParamsDesc = WGPU_BUFFER_DESCRIPTOR_INIT;
		ParamsDesc.size = 32;
		ParamsDesc.usage = WGPUBufferUsage_Uniform;
		ParamsDesc.mappedAtCreation = true;
		WGPUBuffer Params = wgpuDeviceCreateBuffer(GWebGPU.Device, &ParamsDesc);
		const uint32 Values[8] = { Count, uint32(Kind), Comps, uint32((Base - BoundStart) / 4), RowElems, Elems, 0, 0 };
		FMemory::Memcpy(wgpuBufferGetMappedRange(Params, 0, 32), Values, sizeof(Values));
		wgpuBufferUnmap(Params);
		WGPUBindGroupEntry Entries[3] = { WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT };
		Entries[0].binding = 0; Entries[0].buffer = Buffer->Expanded; Entries[0].offset = 0; Entries[0].size = Buffer->ExpandedSize;
		Entries[1].binding = 1; Entries[1].buffer = Buffer->Buffer; Entries[1].offset = BoundStart; Entries[1].size = Base - BoundStart + uint64(Words) * 4;
		Entries[2].binding = 2; Entries[2].buffer = Params; Entries[2].offset = 0; Entries[2].size = 32;
		WGPUBindGroupDescriptor GroupDesc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
		GroupDesc.layout = E.PackLayout;
		GroupDesc.entryCount = 3;
		GroupDesc.entries = Entries;
		WGPUBindGroup Group = wgpuDeviceCreateBindGroup(GWebGPU.Device, &GroupDesc);
		wgpuComputePassEncoderSetBindGroup(Pass, 0, Group, 0, nullptr);
		wgpuComputePassEncoderDispatchWorkgroups(Pass, FMath::Min<uint32>((Count + 63) / 64, 65535), (Count + RowElems - 1) / RowElems, 1);
		wgpuBindGroupRelease(Group);
		wgpuBufferRelease(Params);
		static int32 Logged = 0;
		if (Logged++ < 8)
		{
			UE_LOGF(LogWebGPU, Display, "Typed UAV writes of %ls on %ls packed back from the expanded copy (%u elements)",
				GPixelFormats[Write.Format].Name, *Buffer->GetName().ToString(), Elems);
		}
	}
	wgpuComputePassEncoderEnd(Pass);
	wgpuComputePassEncoderRelease(Pass);
	GTwinWrites.Reset();
}

void WebGPUWriteBufferInOrder(FWebGPUBuffer* Buffer, WGPUCommandEncoder Encoder, uint64 Offset, const void* Data, uint64 Size)
{
	if (Size == 0 || !Buffer->Buffer)
	{
		return;
	}
	// whole 4-byte words, the data at its own offset in them (as WriteBufferPadded)
	const uint64 Start = Offset & ~uint64(3);
	const uint64 Bytes = Align(Offset + Size, 4) - Start;
	WGPUBufferDescriptor Desc = WGPU_BUFFER_DESCRIPTOR_INIT;
	Desc.size = Bytes;
	Desc.usage = WGPUBufferUsage_CopySrc;
	Desc.mappedAtCreation = true;
	WGPUBuffer Staging = wgpuDeviceCreateBuffer(GWebGPU.Device, &Desc);
	uint8* Mapped = static_cast<uint8*>(wgpuBufferGetMappedRange(Staging, 0, size_t(Bytes)));
	if (Mapped)
	{
		FMemory::Memzero(Mapped, Bytes);
		FMemory::Memcpy(Mapped + (Offset - Start), Data, Size);
	}
	wgpuBufferUnmap(Staging);
	wgpuCommandEncoderCopyBufferToBuffer(Encoder, Staging, 0, Buffer->Buffer, Start, Bytes);
	wgpuBufferRelease(Staging);   // the encoder keeps it until the copy ran
	// a buffer with a narrow typed view gets its twin now: made at its first bind instead, it would be filled in a submission
	// of its own that runs before this command buffer, from the bytes before this copy, and keep them (the distance field
	// brick uploads: an 8-bit view of a buffer re-locked every frame lost their first bricks)
	if (!Buffer->Expanded && Buffer->TwinFormatHint)
	{
		WGPUBuffer Twin = nullptr;
		uint64 TwinOffset = 0, TwinSize = 0;
		WebGPUExpandedTypedView(Buffer, EPixelFormat(Buffer->TwinFormatHint), 0, Buffer->GetSize(), Twin, TwinOffset, TwinSize);
	}
	// the twin refills right after the copy, in the same order (a refill at the next bind would run before it)
	if (Buffer->Expanded)
	{
		const EPixelFormat Format = EPixelFormat(Buffer->ExpandedFormat);
		Expand(Buffer, PackedKind(Format), GPixelFormats[Format].NumComponents, GPixelFormats[Format].BlockBytes, Encoder);
		Buffer->ExpandedGeneration = Buffer->WriteGeneration;
	}
}

void WebGPUNoteBufferWrite(FWebGPUBuffer* Buffer)
{
	++Buffer->WriteGeneration;
	if (Buffer->Expanded)
	{
		BumpBindings();
	}
}

void WebGPUReleaseExpanded(WGPUBuffer Expanded)
{
	if (Expanded)
	{
		ForgetBindGroupsUsing(Expanded);
		WebGPUDeferDestroy(Expanded);
	}
}
}
