#!/usr/bin/env python3
# Generates Unreal FArchive serialization for the Vulkan pipeline struct graph from vk.xml.
import argparse
import os
import re
import sys
import xml.etree.ElementTree as ET

# ---- Configuration (edit to change scope) ----------------------------------
ROOTS = [
    "VkGraphicsPipelineCreateInfo",
    "VkComputePipelineCreateInfo",
    "VkRenderPassCreateInfo2",
    "VkRenderPassCreateInfo",  # v1 render pass — both creation paths are supported
    "VkPipelineLayoutCreateInfo",
    # Create-infos for the handles the pipeline graph references (and skips as opaque
    # handles) — so the out-of-process service can rebuild those handles. VkPipeline,
    # VkPipelineLayout and VkRenderPass are already covered by the roots above;
    # VkDescriptorSetLayoutCreateInfo covers VkDescriptorSetLayout
    # (VkPipelineLayoutCreateInfo.pSetLayouts) and VkSamplerCreateInfo covers VkSampler
    # (VkDescriptorSetLayoutBinding.pImmutableSamplers), which VkDescriptorSetLayoutCreateInfo
    # pulls in — this reaches a fixpoint (VkSamplerCreateInfo has no handle members).
    # VkShaderModule (VkPipelineShaderStageCreateInfo.module) is the deliberate EXCEPTION:
    # VkShaderModuleCreateInfo is NOT serialized at all — SPIR-V is large, so the code
    # travels out-of-band through the context's stage-keyed shader-code slots
    # (FVulkanArchiveContext::SetShaderCode/GetShaderCode in VulkanArchiveContext.h), filled
    # manually by the caller on both sides.
    "VkDescriptorSetLayoutCreateInfo",
    "VkSamplerCreateInfo",
    # Instance/device creation graph. VkInstanceCreateInfo and VkDeviceCreateInfo are the
    # top-level roots; the other three are reachable transitively (VkApplicationInfo via
    # VkInstanceCreateInfo.pApplicationInfo, VkDeviceQueueCreateInfo via
    # VkDeviceCreateInfo.pQueueCreateInfos, VkPhysicalDeviceFeatures via
    # VkDeviceCreateInfo.pEnabledFeatures) but are listed explicitly so each gets an
    # operator<< regardless of how the referencing members evolve. No opaque handles.
    "VkInstanceCreateInfo",
    "VkApplicationInfo",
    "VkPhysicalDeviceFeatures",
    "VkDeviceQueueCreateInfo",
    "VkDeviceCreateInfo",
    # Adapter description (pods + fixed arrays + embedded VkPhysicalDeviceLimits /
    # VkPhysicalDeviceSparseProperties) — lets the service record which physical device a
    # capture came from. Plain struct: no sType/pNext, no handles. The `2` variant wraps it
    # with an sType/pNext; extension property nodes on its chain are dropped (reported via
    # LogError) unless added to PNEXT_ALLOWLIST.
    "VkPhysicalDeviceProperties",
    "VkPhysicalDeviceProperties2",
    # Adapter feature description: VkPhysicalDeviceFeatures wrapped with an sType/pNext. With
    # r.Vulkan.UseCoreStructs the engine chains this (followed by the VkPhysicalDeviceVulkan1xFeatures
    # nodes) onto VkDeviceCreateInfo instead of filling pEnabledFeatures, so it is also allowlisted
    # as a pNext node below.
    "VkPhysicalDeviceFeatures2",
]
PNEXT_ALLOWLIST = [
    "VkPipelineFragmentShadingRateStateCreateInfoKHR",
    "VkPipelineShaderStageRequiredSubgroupSizeCreateInfo",
    "VkFragmentShadingRateAttachmentInfoKHR",
    "VkAttachmentReferenceStencilLayout",
    "VkAttachmentDescriptionStencilLayout",
    "VkRenderingAttachmentLocationInfo",
    "VkRenderingInputAttachmentIndexInfo",
    "VkPipelineRobustnessCreateInfo",
    "VkPipelineRenderingCreateInfo",
    "VkPipelineCreateFlags2CreateInfo",
    "VkGraphicsPipelineLibraryCreateInfoEXT",
    "VkPipelineLibraryCreateInfoKHR",
    "VkRenderPassFragmentDensityMapCreateInfoEXT",
    # Bindless pipeline support: the bindless global layout's descriptor set layouts chain
    # VkMutableDescriptorTypeCreateInfoEXT and VkDescriptorSetLayoutBindingFlagsCreateInfo
    # onto VkDescriptorSetLayoutCreateInfo, and descriptor-heap mode chains a per-stage
    # VkShaderDescriptorSetAndBindingMappingInfoEXT onto VkPipelineShaderStageCreateInfo
    # (see FVulkanBindlessDescriptorManager::Init and the pipeline creation paths).
    "VkDescriptorSetLayoutBindingFlagsCreateInfo",
    "VkMutableDescriptorTypeCreateInfoEXT",
    "VkShaderDescriptorSetAndBindingMappingInfoEXT",
    # Every struct VulkanExtensions.cpp can chain onto VkDeviceCreateInfo.pNext
    # (AddToPNext(DeviceCreateInfo, ...) in the PreCreateDevice overrides), so a captured
    # device create info round-trips with its full feature chain. Names are the registry's
    # CANONICAL structs — the engine's KHR/EXT-suffixed spellings that are registry aliases
    # (e.g. VkPhysicalDeviceSynchronization2FeaturesKHR) resolve to these; alias types are
    # typedefs of the same struct with the same sType value, so they serialize identically.
    "VkDeviceDiagnosticsConfigCreateInfoNV",
    "VkDevicePipelineBinaryInternalCacheControlKHR",
    "VkPhysicalDevice16BitStorageFeatures",
    "VkPhysicalDeviceAccelerationStructureFeaturesKHR",
    "VkPhysicalDeviceAddressBindingReportFeaturesEXT",
    "VkPhysicalDeviceBufferDeviceAddressFeatures",
    "VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR",
    "VkPhysicalDeviceDescriptorBufferFeaturesEXT",
    "VkPhysicalDeviceDescriptorHeapFeaturesEXT",
    "VkPhysicalDeviceDescriptorIndexingFeatures",
    "VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT",
    "VkPhysicalDeviceDiagnosticsConfigFeaturesNV",
    "VkPhysicalDeviceDynamicRenderingFeatures",
    "VkPhysicalDeviceDynamicRenderingLocalReadFeatures",
    "VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT",
    "VkPhysicalDeviceExtendedDynamicState2FeaturesEXT",
    "VkPhysicalDeviceExtendedDynamicState3FeaturesEXT",
    "VkPhysicalDeviceExtendedDynamicStateFeaturesEXT",
    "VkPhysicalDeviceFaultFeaturesEXT",
    "VkPhysicalDeviceFragmentDensityMap2FeaturesEXT",
    "VkPhysicalDeviceFragmentDensityMapFeaturesEXT",
    "VkPhysicalDeviceFragmentShaderBarycentricFeaturesKHR",
    "VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT",
    "VkPhysicalDeviceFragmentShadingRateFeaturesKHR",
    "VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT",
    "VkPhysicalDeviceHostImageCopyFeatures",
    "VkPhysicalDeviceHostQueryResetFeatures",
    "VkPhysicalDeviceImageCompressionControlFeaturesEXT",
    "VkPhysicalDeviceImageRobustnessFeatures",
    "VkPhysicalDeviceMaintenance4Features",
    "VkPhysicalDeviceMaintenance5Features",
    "VkPhysicalDeviceMaintenance6Features",
    "VkPhysicalDeviceMaintenance7FeaturesKHR",
    "VkPhysicalDeviceMaintenance9FeaturesKHR",
    "VkPhysicalDeviceMeshShaderFeaturesEXT",
    "VkPhysicalDeviceMultiviewFeatures",
    "VkPhysicalDeviceMutableDescriptorTypeFeaturesEXT",
    "VkPhysicalDevicePipelineBinaryFeaturesKHR",
    "VkPhysicalDevicePipelineCreationCacheControlFeatures",
    "VkPhysicalDevicePresentId2FeaturesKHR",
    "VkPhysicalDevicePresentTimingFeaturesEXT",
    "VkPhysicalDeviceRayQueryFeaturesKHR",
    "VkPhysicalDeviceRayTracingLinearSweptSpheresFeaturesNV",
    "VkPhysicalDeviceRayTracingPipelineFeaturesKHR",
    "VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR",
    "VkPhysicalDeviceRayTracingValidationFeaturesNV",
    "VkPhysicalDeviceRobustness2FeaturesKHR",
    "VkPhysicalDeviceSamplerYcbcrConversionFeatures",
    "VkPhysicalDeviceScalarBlockLayoutFeatures",
    "VkPhysicalDeviceSeparateDepthStencilLayoutsFeatures",
    "VkPhysicalDeviceShaderAtomicInt64Features",
    "VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures",
    "VkPhysicalDeviceShaderFloat16Int8Features",
    "VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT",
    "VkPhysicalDeviceShaderObjectFeaturesEXT",
    "VkPhysicalDeviceShaderUntypedPointersFeaturesKHR",
    "VkPhysicalDeviceSubgroupSizeControlFeatures",
    "VkPhysicalDeviceSynchronization2Features",
    "VkPhysicalDeviceTextureCompressionASTCHDRFeatures",
    "VkPhysicalDeviceTimelineSemaphoreFeatures",
    "VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT",
    # Core Vulkan 1.1-1.4 feature and property structures. With r.Vulkan.UseCoreStructs the engine
    # queries and enables promoted features through these instead of the per-extension structures
    # above: VkPhysicalDeviceFeatures2 and the VkPhysicalDeviceVulkan1xFeatures nodes chain onto
    # VkDeviceCreateInfo (and the features onto VkPhysicalDeviceFeatures2), the
    # VkPhysicalDeviceVulkan1xProperties nodes onto VkPhysicalDeviceProperties2.
    "VkPhysicalDeviceFeatures2",
    "VkPhysicalDeviceVulkan11Features",
    "VkPhysicalDeviceVulkan12Features",
    "VkPhysicalDeviceVulkan13Features",
    "VkPhysicalDeviceVulkan14Features",
    "VkPhysicalDeviceVulkan11Properties",
    "VkPhysicalDeviceVulkan12Properties",
    "VkPhysicalDeviceVulkan13Properties",
    "VkPhysicalDeviceVulkan14Properties",
]
TARGET_API = "vulkan"


class Member:
    def __init__(self, name, type, ptr_depth, is_const, fixed_len, length, optional, values,
                 altlen=None, selector=None, selection=None):
        self.name = name
        self.type = type
        self.ptr_depth = ptr_depth
        self.is_const = is_const
        self.fixed_len = fixed_len
        self.length = length
        self.optional = optional
        self.values = values
        # C-evaluable length expression for latexmath `len` members (e.g. "codeSize / 4").
        self.altlen = altlen
        # Discriminated unions: a union-typed member names its sibling discriminator via
        # `selector`; each union arm names the discriminator value that activates it via
        # `selection` (e.g. VkDescriptorSetAndBindingMappingEXT.sourceData / .source).
        self.selector = selector
        self.selection = selection

    def __repr__(self):
        return f"Member({self.name}:{self.type}*{self.ptr_depth})"


class Struct:
    def __init__(self, name, category, extends, protect, members):
        self.name = name
        self.category = category
        self.extends = extends
        self.protect = protect
        self.members = members


class Registry:
    def __init__(self):
        self.structs = {}
        self.handles = set()
        self.header_version = "0"


def _api_ok(elem):
    """True unless an api= attribute excludes the target API."""
    api = elem.get("api")
    return api is None or TARGET_API in api.split(",")


def _member_text(member_elem):
    """Concatenate this element's text and tail fragments excluding child <name>/<type>."""
    parts = [member_elem.text or ""]
    for child in member_elem:
        if child.tag not in ("type", "name"):
            parts.append(child.text or "")
        parts.append(child.tail or "")
    return "".join(parts)


def _parse_member(member_elem):
    type_elem = member_elem.find("type")
    name_elem = member_elem.find("name")
    if type_elem is None or name_elem is None:
        return None
    type_name = (type_elem.text or "").strip()
    name = (name_elem.text or "").strip()

    # Pointer depth: count '*' between </type> and <name> plus leading 'const'.
    between = type_elem.tail or ""
    ptr_depth = between.count("*")
    full = _member_text(member_elem)
    is_const = "const" in full

    # Fixed array: "[4]" after <name>, or an <enum> child constant.
    fixed_len = None
    tail = (name_elem.tail or "").strip()
    m = re.search(r"\[(\w+)\]", tail)
    if m:
        fixed_len = m.group(1)
    enum_elem = member_elem.find("enum")
    if enum_elem is not None and enum_elem.text:
        fixed_len = enum_elem.text.strip()

    return Member(
        name=name,
        type=type_name,
        ptr_depth=ptr_depth,
        is_const=is_const,
        fixed_len=fixed_len,
        length=member_elem.get("len"),
        optional=member_elem.get("optional") == "true",
        values=member_elem.get("values"),
        altlen=member_elem.get("altlen"),
        selector=member_elem.get("selector"),
        selection=member_elem.get("selection"),
    )


def parse_registry(xml_text):
    root = ET.fromstring(xml_text)
    reg = Registry()
    for type_elem in root.iter("type"):
        category = type_elem.get("category")
        if category == "handle":
            name_elem = type_elem.find("name")
            if name_elem is not None and name_elem.text:
                reg.handles.add(name_elem.text.strip())
            continue
        if category == "define":
            name_elem = type_elem.find("name")
            if name_elem is not None and (name_elem.text or "").strip() == "VK_HEADER_VERSION":
                if not _api_ok(type_elem):
                    continue
                tail = (name_elem.tail or "").strip()
                m = re.search(r"(\d+)", tail)
                if m:
                    reg.header_version = m.group(1)
            continue
        if category in ("struct", "union"):
            name = type_elem.get("name")
            if not name:
                continue
            extends = []
            if type_elem.get("structextends"):
                extends = type_elem.get("structextends").split(",")
            members = []
            seen = set()
            for member_elem in type_elem.findall("member"):
                if not _api_ok(member_elem):
                    continue
                parsed = _parse_member(member_elem)
                if parsed is None or parsed.name in seen:
                    continue
                seen.add(parsed.name)
                members.append(parsed)
            reg.structs[name] = Struct(name, category, extends, None, members)
    return reg


class GenError(Exception):
    pass


def is_handle(type_name, reg):
    return type_name in reg.handles


def is_struct(type_name, reg):
    return type_name in reg.structs and reg.structs[type_name].category == "struct"


def is_union(type_name, reg):
    return type_name in reg.structs and reg.structs[type_name].category == "union"


# Strategies whose member.type names another struct/union we must also emit.
_STRUCT_REF_STRATEGIES = {"struct_array", "opt_struct", "fixed_struct", "struct_value",
                          "selected_union"}


def _referenced_structs(struct, reg):
    refs = set()
    for member in struct.members:
        strat = classify(struct, member, reg)
        if strat in _STRUCT_REF_STRATEGIES:
            refs.add(member.type)
        # Also add any member.type that is registered (struct or union) but not classified
        # as a struct_* strategy. This catches embedded unions and other aggregates.
        elif member.type in reg.structs:
            refs.add(member.type)
    return refs


def compute_closure(reg, roots, pnext_allowlist):
    closure = set()
    work = list(roots)
    allowlist = set(pnext_allowlist)

    def visit(name):
        if name in closure:
            return
        struct = reg.structs.get(name)
        if struct is None:
            raise GenError(f"closure references unknown type '{name}'")
        if struct.category == "union":
            # Only discriminated unions are serializable: every arm must carry a `selection`
            # attribute naming the discriminator value that activates it (the member that
            # embeds the union reached us through the `selected_union` strategy, which
            # requires the sibling `selector`). Anything else has no safe wire format.
            missing = [m.name for m in struct.members if not m.selection]
            if missing:
                raise GenError(f"union '{name}' entered the serialization closure but arms "
                               f"{missing} carry no selection attribute")
        closure.add(name)
        work.extend(_referenced_structs(struct, reg))
        # Pull in allowlisted pNext structs that extend this struct.
        for ext_name in allowlist:
            ext = reg.structs.get(ext_name)
            if ext is not None and name in ext.extends:
                work.append(ext_name)

    while work:
        visit(work.pop())
    return sorted(closure)


def classify(struct, member, reg):
    if member.values is not None and member.type == "VkStructureType":
        return "stype"
    if member.name == "pNext":
        return "pnext"

    # Unions are only serializable when discriminated: an embedded union VALUE whose member
    # carries a `selector` attribute (naming the sibling discriminator). Pointers to unions,
    # union arrays, and selector-less unions have no safe wire format — fail loud rather than
    # serializing raw bytes that may hold pointers (e.g. pEmbeddedSampler arms).
    if is_union(member.type, reg):
        if member.ptr_depth == 0 and member.fixed_len is None and member.selector:
            return "selected_union"
        raise GenError(f"{struct.name}.{member.name}: union '{member.type}' is not "
                       f"serializable (needs a selector attribute on an embedded value; "
                       f"ptr_depth={member.ptr_depth}, fixed_len={member.fixed_len}, "
                       f"selector={member.selector})")

    # Array of null-terminated C strings: `const char* const*` whose len is
    # "<count>,null-terminated" (e.g. VkInstanceCreateInfo.ppEnabledLayerNames /
    # ppEnabledExtensionNames). The first len token is the count member; each element is its
    # own C string. Must precede the comma-len and pointer-depth guards below, which would
    # otherwise reject this (legitimate) two-dimensional shape.
    if (member.ptr_depth == 2 and member.type == "char" and member.length
            and member.length.endswith("null-terminated") and "," in member.length):
        return "string_array"

    # latexmath `len` forms can't be evaluated directly, but the registry provides a
    # C-evaluable `altlen` for them (e.g. pCode -> "codeSize / 4"). An OPTIONAL such array
    # (VkPipelineMultisampleStateCreateInfo.pSampleMask) is skipped by decision — the engine
    # always leaves it null. A REQUIRED one (VkShaderModuleCreateInfo.pCode — the SPIR-V) is
    # serialized as a counted array using altlen. Required latexmath with no altlen fails loud.
    if member.length and "latexmath" in member.length:
        if member.ptr_depth >= 1 and member.optional:
            return "skip_array"
        if member.ptr_depth >= 1 and member.altlen:
            return "latexmath_array"
        raise GenError(f"{struct.name}.{member.name}: unsupported required len='{member.length}' "
                       f"(no altlen)")
    # Multi-dimensional lengths (comma-separated) are unsupported.
    if member.length and "," in member.length:
        raise GenError(f"{struct.name}.{member.name}: unsupported len='{member.length}'")

    # Fixed-size arrays (T x[N]) — no pointer.
    if member.fixed_len and member.ptr_depth == 0:
        return "fixed_struct" if is_struct(member.type, reg) else "fixed_pod"

    # Pointers.
    if member.ptr_depth >= 1:
        if member.length == "null-terminated":
            return "string"
        # Double (or deeper) pointers (e.g. arrays of strings/pointers) are not
        # supported — fail loudly rather than silently mishandling them.
        if member.ptr_depth >= 2:
            raise GenError(f"{struct.name}.{member.name}: unsupported pointer depth "
                           f"{member.ptr_depth} (type={member.type}, len={member.length})")
        if member.type == "void" and member.length:
            return "blob"
        if is_handle(member.type, reg):
            return "handle_array" if member.length else "handle"
        if member.length:
            return "struct_array" if is_struct(member.type, reg) else "pod_array"
        if is_struct(member.type, reg):
            return "opt_struct"
        # Pointer to a single POD/enum scalar with no length (e.g. an optional
        # VkRenderingInputAttachmentIndexInfo.pDepthInputAttachmentIndex).
        return "opt_pod"

    # Scalars.
    if is_handle(member.type, reg):
        return "handle"
    if is_struct(member.type, reg):
        # Embedded struct value — serialize via its operator<<.
        return "struct_value"
    return "pod"


_BANNER_TMPL = ("// *** GENERATED - DO NOT EDIT *** "
                "(GenerateVulkanArchive.py, VK_HEADER_VERSION {ver})\n")


def _pointer_ref(member):
    """Expression for a pointer member passed to the `const T*&` serialization helpers.

    Returned-only structs declare non-const pointer members (e.g.
    VkPhysicalDeviceVulkan14Properties.pCopySrcLayouts is `VkImageLayout*`), which cannot bind to
    a `const T*&` parameter; cast those to the const spelling (the cast only adds const).
    """
    v = f"V.{member.name}"
    if member.is_const:
        return v
    return f"const_cast<const {member.type}*&>({v})"


def emit_member(struct, member, reg):
    strat = classify(struct, member, reg)
    v = f"V.{member.name}"
    p = _pointer_ref(member)
    if strat == "stype":
        # Validate against the registry's required value: catches an sType the caller never
        # set (save) and a corrupt/desynced stream (load).
        return (f"\tCtx.SerializePod({v}); // [stype]\n"
                f"\tif ({v} != {member.values}) {{ Ctx.LogError(\"{struct.name}: unexpected "
                f"sType (unset by caller on save, or corrupt/desynced stream on load)\"); }}")
    if strat == "pnext":
        return f"\tVulkanArchive::SerializePNextChain(Ctx, {v}); // [pnext]"
    if strat == "handle":
        return (f"\tif (Ctx.IsLoading()) {{ {v} = VK_NULL_HANDLE; }} // [handle skip]")
    if strat == "handle_array":
        return (f"\tif (Ctx.IsLoading()) {{ {v} = nullptr; }} // [handle array skip]")
    if strat == "pod":
        return f"\tCtx.SerializePod({v}); // [pod]"
    if strat == "struct_value":
        return f"\tCtx << {v}; // [struct value]"
    if strat == "fixed_pod":
        return f"\tCtx.SerializeBytes(&{v}[0], sizeof({v})); // [fixed pod]"
    if strat == "fixed_struct":
        return (f"\tfor (uint32_t I = 0; I < {member.fixed_len}; ++I) {{ Ctx << {v}[I]; }}"
                f" // [fixed struct]")
    if strat == "string":
        return f"\tVulkanArchive::SerializeString(Ctx, {p}); // [string]"
    if strat == "string_array":
        count = member.length.split(",")[0]
        return (f"\tVulkanArchive::SerializeStringArray(Ctx, {v}, V.{count});"
                f" // [string array]")
    if strat == "blob":
        return f"\tVulkanArchive::SerializeBlob(Ctx, {p}, V.{member.length}); // [blob]"
    if strat == "pod_array":
        return (f"\tVulkanArchive::SerializePodArray(Ctx, {p}, V.{member.length});"
                f" // [pod array]")
    if strat == "struct_array":
        return (f"\tVulkanArchive::SerializeStructArray(Ctx, {p}, V.{member.length});"
                f" // [struct array]")
    if strat == "opt_struct":
        return f"\tVulkanArchive::SerializeOptional(Ctx, {p}); // [opt struct]"
    if strat == "opt_pod":
        return f"\tVulkanArchive::SerializeOptionalPod(Ctx, {p}); // [opt pod]"
    if strat == "selected_union":
        names = [mm.name for mm in struct.members]
        if member.selector not in names:
            raise GenError(f"{struct.name}.{member.name}: selector '{member.selector}' is not "
                           f"a member of the struct")
        if names.index(member.selector) > names.index(member.name):
            raise GenError(f"{struct.name}.{member.name}: selector '{member.selector}' must "
                           f"precede the union in member order (needed on load)")
        return (f"\tSerializeUnion(Ctx, {v}, (uint32_t)V.{member.selector});"
                f" // [selected union: discriminator={member.selector}]")
    if strat == "skip_array":
        return (f"\tVulkanArchive::SerializeSkippedArray(Ctx, {p}, \"{struct.name}."
                f"{member.name}: non-null value dropped on save (member is never "
                f"serialized)\"); // [skip_array: non-evaluable len]")
    if strat == "latexmath_array":
        count = _altlen_to_cpp(member.altlen, struct)
        helper = "SerializeStructArray" if is_struct(member.type, reg) else "SerializePodArray"
        return (f"\tVulkanArchive::{helper}(Ctx, {p}, (uint32_t)({count}));"
                f" // [latexmath array: altlen={member.altlen}]")
    raise GenError(f"no emitter for strategy '{strat}' ({struct.name}.{member.name})")


def _altlen_to_cpp(altlen, struct):
    """Turn a registry altlen expression into C++ by qualifying sibling member names with V.

    e.g. "codeSize / 4" -> "V.codeSize / 4" for VkShaderModuleCreateInfo.
    """
    names = {m.name for m in struct.members}
    return re.sub(r"[A-Za-z_]\w*", lambda mo: f"V.{mo.group(0)}" if mo.group(0) in names else mo.group(0), altlen)


def emit_union(struct, reg):
    """Discriminated-union serializer: switch on the selector value the containing struct
    serialized just before the union (member-order validation in emit_member guarantees it
    is available on load). Each case serializes only the active arm, so save and load stay
    symmetric; an unknown selector serializes nothing in both directions and is reported.
    """
    lines = [f"inline void SerializeUnion(FVulkanArchiveContext& Ctx, {struct.name}& V, uint32_t Selector)",
             "{",
             "\tswitch (Selector)",
             "\t{"]
    for member in struct.members:
        if not member.selection:
            raise GenError(f"union {struct.name}.{member.name}: arm has no selection attribute")
        strat = classify(struct, member, reg)
        if strat == "struct_value":
            action = f"Ctx << V.{member.name};"
        elif strat == "pod":
            action = f"Ctx.SerializePod(V.{member.name});"
        else:
            raise GenError(f"union {struct.name}.{member.name}: unsupported arm strategy "
                           f"'{strat}' (only plain structs and pods)")
        lines.append(f"\tcase {member.selection}: {action} break; // [{strat} arm]")
    lines.append("\tdefault:")
    lines.append("\t{")
    lines.append("\t\tchar Msg[128];")
    lines.append(f"\t\t(void)snprintf(Msg, sizeof(Msg), \"{struct.name}: unknown selector "
                 f"value %u; union left unserialized\", Selector);")
    lines.append("\t\tCtx.LogError(Msg);")
    lines.append("\t\tbreak;")
    lines.append("\t}")
    lines.append("\t}")
    lines.append("}")
    return "\n".join(lines)


def emit_operator(struct, reg):
    lines = [f"inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, {struct.name}& V)",
             "{"]
    for member in struct.members:
        lines.append(emit_member(struct, member, reg))
    lines.append("\treturn Ctx;")
    lines.append("}")
    return "\n".join(lines)


def emit_pnext_chain(reg, closure, allowlist):
    """Generate SerializePNextChain (both directions).

    The chain is serialized recursively *through each node's own pNext member*: a struct's
    pNext member emits a SerializePNextChain call, which writes [tag][node fields] for the
    first recognized node, and that node's own operator<< then serializes its pNext member
    (the next sibling) the same way. Recursion ends at a 0 terminator. This avoids any
    double-walk and needs no explicit sibling loop. On load, each recognized node is
    arena-allocated (Ctx.Alloc), its sType set, deserialized, and linked into the chain.
    """
    entries = [n for n in allowlist if n in closure]
    allowed_cases, save_cases, load_cases = [], [], []
    for name in entries:
        s = reg.structs[name]
        stype_member = next((m for m in s.members if m.values), None)
        if stype_member is None:
            raise GenError(f"pNext struct '{name}' has no sType member")
        stype = stype_member.values
        allowed_cases.append(f"\tcase {stype}: return true;")
        save_cases.append(
            f"\t\tcase {stype}: {{ {name}* Node = ({name}*)Cur; Ctx << *Node; break; }}")
        load_cases.append(
            f"\t\tcase {stype}:\n"
            f"\t\t{{\n"
            f"\t\t\t{name}* Node = Ctx.Alloc<{name}>();\n"
            f"\t\t\tNode->sType = {stype};\n"
            f"\t\t\tCtx << *Node;\n"
            f"\t\t\tpNext = Node;\n"
            f"\t\t\tbreak;\n"
            f"\t\t}}")
    allowed_body = "\n".join(allowed_cases)
    save_body = "\n".join(save_cases)
    load_body = "\n".join(load_cases)
    return f"""namespace VulkanArchive {{

inline bool IsAllowedPNext(VkStructureType SType)
{{
\tswitch (SType)
\t{{
{allowed_body}
\tdefault: return false;
\t}}
}}

inline void SerializePNextChain(FVulkanArchiveContext& Ctx, const void*& pNext)
{{
\tif (Ctx.IsSaving())
\t{{
\t\t// Advance to the first node we can serialize; unknown nodes are dropped, and each
\t\t// drop is reported (the reconstructed chain will be missing that node).
\t\tconst VkBaseInStructure* Cur = (const VkBaseInStructure*)pNext;
\t\twhile (Cur && !IsAllowedPNext(Cur->sType))
\t\t{{
\t\t\tchar Msg[96];
\t\t\t(void)snprintf(Msg, sizeof(Msg), "SerializePNextChain: dropped unrecognized pNext node (sType=%d)", (int)Cur->sType);
\t\t\tCtx.LogError(Msg);
\t\t\tCur = Cur->pNext;
\t\t}}
\t\tuint32_t Tag = Cur ? (uint32_t)Cur->sType : 0u;
\t\tCtx.SerializePodValue(Tag);
\t\tswitch ((VkStructureType)Tag)
\t\t{{
{save_body}
\t\tdefault: break; // Tag == 0: end of chain
\t\t}}
\t}}
\telse
\t{{
\t\tuint32_t Tag = 0;
\t\tCtx.SerializePodValue(Tag);
\t\tpNext = nullptr;
\t\tswitch ((VkStructureType)Tag)
\t\t{{
{load_body}
\t\tdefault:
\t\t\tif (Tag != 0u)
\t\t\t{{
\t\t\t\t// A non-zero tag we do not recognize: the stream was written by a different
\t\t\t\t// allowlist (version mismatch) or is corrupt. The node body cannot be parsed,
\t\t\t\t// so the stream is desynced from here on.
\t\t\t\tchar Msg[96];
\t\t\t\t(void)snprintf(Msg, sizeof(Msg), "SerializePNextChain: unknown pNext tag %u in stream (corrupt or version-mismatched data)", Tag);
\t\t\t\tCtx.LogError(Msg);
\t\t\t}}
\t\t\tbreak; // Tag == 0: end of chain
\t\t}}
\t}}
}}

// Some chained structs (e.g. VkAttachmentReferenceStencilLayout) expose a non-const
// void* pNext; forward those to the const overload.
inline void SerializePNextChain(FVulkanArchiveContext& Ctx, void*& pNext)
{{
\tconst void* Tmp = pNext;
\tSerializePNextChain(Ctx, Tmp);
\tpNext = const_cast<void*>(Tmp);
}}

}} // namespace VulkanArchive"""


def emit_header(reg, closure, allowlist, header_version):
    """Emit the whole header-only unit: forward declarations, then inline definitions.

    Everything is `inline`, so the single generated .h needs no companion .cpp. Forward
    declarations of every operator<< and of SerializePNextChain precede the definitions so
    that any operator can reference any other (directly or via the helper templates)
    regardless of emission order. Serializers take FVulkanArchiveContext& (the abstract base);
    the archive/allocator behaviour is provided by the caller's derived context via virtual
    Serialize()/Alloc(), so the same generated code serves the engine (FArchive-backed) and
    the PSO service (std::vector-backed).
    """
    out = [_BANNER_TMPL.format(ver=header_version)]
    out.append("#pragma once\n")
    out.append('#include "VulkanArchiveContext.h"')
    out.append('#include "vulkan/vulkan.h"')
    out.append('#include <stdio.h> // snprintf for LogError diagnostics\n')

    out.append("// --- Forward declarations (header-only: all definitions are inline below) ---")
    for name in closure:
        if reg.structs[name].category == "union":
            out.append(f"inline void SerializeUnion(FVulkanArchiveContext& Ctx, {name}& V, uint32_t Selector);")
        else:
            out.append(f"inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, {name}& V);")
    out.append("")

    # The pNext dispatch (IsAllowedPNext + both SerializePNextChain overloads) goes here, after
    # the operator<< forward declarations it calls and before the operator<< definitions that
    # call it — a single VulkanArchive namespace block.
    out.append(emit_pnext_chain(reg, closure, allowlist))
    out.append("")

    out.append("// --- Definitions ---")
    for name in closure:
        struct = reg.structs[name]
        out.append(emit_union(struct, reg) if struct.category == "union"
                   else emit_operator(struct, reg))
        out.append("")
    return "\n".join(out)


def generate(reg):
    closure = compute_closure(reg, ROOTS, PNEXT_ALLOWLIST)
    return emit_header(reg, closure, PNEXT_ALLOWLIST, reg.header_version)


def main(argv):
    # This script lives at Engine/Source/ThirdParty/Vulkan/serialization/, and emits the
    # generated header next to itself (alongside the hand-written VulkanArchiveContext.h).
    here = os.path.dirname(os.path.abspath(__file__))
    default_xml = os.path.abspath(os.path.join(
        here, "..", "share", "vulkan", "registry", "vk.xml"))
    default_out = here
    parser = argparse.ArgumentParser(description="Generate Vulkan FArchive serializers.")
    parser.add_argument("--registry", default=default_xml)
    parser.add_argument("--out", default=default_out)
    args = parser.parse_args(argv)

    with open(args.registry, "r", encoding="utf-8") as f:
        reg = parse_registry(f.read())
    header = generate(reg)

    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "VulkanArchiveGen.h"), "w", encoding="utf-8", newline="\n") as f:
        f.write(header)
    print(f"Generated VulkanArchiveGen.h ({len(reg.structs)} structs parsed, "
          f"VK_HEADER_VERSION {reg.header_version}) -> {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
