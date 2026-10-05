import os
import unittest
import GenerateVulkanArchive as gen

REAL_XML = os.path.abspath(os.path.join(
    os.path.dirname(__file__), "..", "share", "vulkan", "registry", "vk.xml"))

FIXTURE = """<registry>
  <types>
    <type category="handle" objtypeenum="VK_OBJECT_TYPE_PIPELINE_LAYOUT">
      <type>VK_DEFINE_HANDLE</type>(<name>VkPipelineLayout</name>)</type>
    <type api="vulkan,vulkansc" category="define">#define <name>VK_HEADER_VERSION</name> 341</type>
    <type category="struct" name="VkSpecializationInfo">
      <member optional="true"><type>uint32_t</type><name>mapEntryCount</name></member>
      <member len="mapEntryCount">const <type>VkSpecializationMapEntry</type>* <name>pMapEntries</name></member>
      <member optional="true"><type>size_t</type><name>dataSize</name></member>
      <member len="dataSize">const <type>void</type>* <name>pData</name></member>
    </type>
    <type category="struct" name="VkPipelineColorBlendStateCreateInfo" structextends="VkX">
      <member values="VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO"><type>VkStructureType</type><name>sType</name></member>
      <member optional="true">const <type>void</type>* <name>pNext</name></member>
      <member api="vulkan,vulkanbase" len="attachmentCount">const <type>VkPipelineColorBlendAttachmentState</type>* <name>pAttachments</name></member>
      <member api="vulkansc" len="attachmentCount">const <type>VkPipelineColorBlendAttachmentState</type>* <name>pAttachments</name></member>
      <member><type>float</type><name>blendConstants</name>[4]</member>
    </type>
  </types>
</registry>"""

class TestParse(unittest.TestCase):
    def setUp(self):
        self.reg = gen.parse_registry(FIXTURE)

    def test_header_version(self):
        self.assertEqual(self.reg.header_version, "341")

    def test_handle_recorded(self):
        self.assertIn("VkPipelineLayout", self.reg.handles)

    def test_structs_present(self):
        self.assertIn("VkSpecializationInfo", self.reg.structs)
        self.assertIn("VkPipelineColorBlendStateCreateInfo", self.reg.structs)

    def test_member_pointer_and_len(self):
        s = self.reg.structs["VkSpecializationInfo"]
        m = {mm.name: mm for mm in s.members}
        self.assertEqual(m["mapEntryCount"].type, "uint32_t")
        self.assertEqual(m["mapEntryCount"].ptr_depth, 0)
        self.assertEqual(m["pMapEntries"].type, "VkSpecializationMapEntry")
        self.assertEqual(m["pMapEntries"].ptr_depth, 1)
        self.assertEqual(m["pMapEntries"].length, "mapEntryCount")
        self.assertEqual(m["pData"].type, "void")
        self.assertEqual(m["pData"].length, "dataSize")

    def test_fixed_array(self):
        s = self.reg.structs["VkPipelineColorBlendStateCreateInfo"]
        m = {mm.name: mm for mm in s.members}
        self.assertEqual(m["blendConstants"].fixed_len, "4")
        self.assertEqual(m["sType"].values, "VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO")
        self.assertEqual(s.extends, ["VkX"])

    def test_api_filtering_dedupes_members(self):
        # The vulkansc-only pAttachments row must be dropped, leaving exactly one.
        s = self.reg.structs["VkPipelineColorBlendStateCreateInfo"]
        names = [mm.name for mm in s.members]
        self.assertEqual(names.count("pAttachments"), 1)

class TestClassify(unittest.TestCase):
    def setUp(self):
        self.reg = gen.parse_registry(FIXTURE)
        # Register handle + a POD-only struct used by classification.
        self.reg.structs["VkSpecializationMapEntry"] = gen.Struct(
            "VkSpecializationMapEntry", "struct", [], None, [])

    def c(self, struct_name, member_name):
        s = self.reg.structs[struct_name]
        m = next(mm for mm in s.members if mm.name == member_name)
        return gen.classify(s, m, self.reg)

    def test_stype(self):
        self.assertEqual(self.c("VkPipelineColorBlendStateCreateInfo", "sType"), "stype")

    def test_pnext(self):
        self.assertEqual(self.c("VkPipelineColorBlendStateCreateInfo", "pNext"), "pnext")

    def test_pod_scalar(self):
        self.assertEqual(self.c("VkSpecializationInfo", "mapEntryCount"), "pod")

    def test_fixed_pod_array(self):
        self.assertEqual(self.c("VkPipelineColorBlendStateCreateInfo", "blendConstants"), "fixed_pod")

    def test_struct_array(self):
        self.assertEqual(self.c("VkSpecializationInfo", "pMapEntries"), "struct_array")

    def test_blob(self):
        self.assertEqual(self.c("VkSpecializationInfo", "pData"), "blob")

    def test_handle_scalar(self):
        s = gen.Struct("VkTmp", "struct", [], None, [
            gen.Member("layout", "VkPipelineLayout", 0, False, None, None, True, None)])
        self.reg.structs["VkTmp"] = s
        self.assertEqual(gen.classify(s, s.members[0], self.reg), "handle")

    def test_unclassifiable_raises(self):
        s = gen.Struct("VkBad", "struct", [], None, [
            gen.Member("weird", "void", 2, False, None, None, False, None)])
        with self.assertRaises(gen.GenError):
            gen.classify(s, s.members[0], self.reg)

    def test_skip_array_optional_latexmath(self):
        s = gen.Struct("VkMS", "struct", [], None, [
            gen.Member("pSampleMask", "VkSampleMask", 1, True, None,
                       "latexmath:[\\lceil{rasterizationSamples \\over 32}\\rceil]", True, None)])
        self.reg.structs["VkMS"] = s
        self.assertEqual(gen.classify(s, s.members[0], self.reg), "skip_array")

    def test_required_latexmath_raises(self):
        s = gen.Struct("VkReq", "struct", [], None, [
            gen.Member("pData", "void", 1, True, None, "latexmath:[x]", False, None)])
        self.reg.structs["VkReq"] = s
        with self.assertRaises(gen.GenError):
            gen.classify(s, s.members[0], self.reg)

class TestClosure(unittest.TestCase):
    def setUp(self):
        self.reg = gen.parse_registry(FIXTURE)
        self.reg.structs["VkSpecializationMapEntry"] = gen.Struct(
            "VkSpecializationMapEntry", "struct", [], None, [])

    def test_root_and_referenced_struct_included(self):
        closure = gen.compute_closure(self.reg, ["VkSpecializationInfo"], [])
        self.assertIn("VkSpecializationInfo", closure)
        self.assertIn("VkSpecializationMapEntry", closure)  # via pMapEntries struct_array

    def test_pnext_allowlist_pulled_in(self):
        # VkPipelineColorBlendStateCreateInfo has structextends="VkX"; make VkX a root.
        self.reg.structs["VkX"] = gen.Struct("VkX", "struct", [], None, [
            gen.Member("sType", "VkStructureType", 0, False, None, None, False, "VK_X"),
            gen.Member("pNext", "void", 1, True, None, None, True, None)])
        closure = gen.compute_closure(
            self.reg, ["VkX"], ["VkPipelineColorBlendStateCreateInfo"])
        self.assertIn("VkPipelineColorBlendStateCreateInfo", closure)

    def test_sorted_deterministic(self):
        closure = gen.compute_closure(self.reg, ["VkSpecializationInfo"], [])
        self.assertEqual(closure, sorted(closure))

    def test_union_in_closure_raises(self):
        self.reg.structs["VkU"] = gen.Struct("VkU", "union", [], None, [])
        self.reg.structs["VkHasUnion"] = gen.Struct("VkHasUnion", "struct", [], None, [
            gen.Member("u", "VkU", 0, False, None, None, False, None)])
        with self.assertRaises(gen.GenError):
            gen.compute_closure(self.reg, ["VkHasUnion"], [])

class TestEmit(unittest.TestCase):
    def setUp(self):
        self.reg = gen.parse_registry(FIXTURE)
        self.reg.structs["VkSpecializationMapEntry"] = gen.Struct(
            "VkSpecializationMapEntry", "struct", [], None, [])

    def em(self, struct_name, member_name):
        s = self.reg.structs[struct_name]
        m = next(mm for mm in s.members if mm.name == member_name)
        return gen.emit_member(s, m, self.reg)

    def test_pod_member(self):
        self.assertIn("SerializePod(V.mapEntryCount)", self.em("VkSpecializationInfo", "mapEntryCount"))

    def test_struct_array_member(self):
        out = self.em("VkSpecializationInfo", "pMapEntries")
        self.assertIn("SerializeStructArray(Ctx, V.pMapEntries, V.mapEntryCount)", out)

    def test_blob_member(self):
        out = self.em("VkSpecializationInfo", "pData")
        self.assertIn("SerializeBlob(Ctx, V.pData, V.dataSize)", out)

    def test_fixed_pod_member(self):
        out = self.em("VkPipelineColorBlendStateCreateInfo", "blendConstants")
        self.assertIn("sizeof(V.blendConstants)", out)

    def test_header_has_decl_and_banner(self):
        closure = ["VkSpecializationInfo", "VkSpecializationMapEntry"]
        h = gen.emit_header(self.reg, closure, [], "341")
        self.assertIn("DO NOT EDIT", h)
        self.assertIn("VK_HEADER_VERSION 341", h)
        self.assertIn("operator<<(FVulkanArchiveContext& Ctx, VkSpecializationInfo& V)", h)

    def test_header_is_header_only_over_abstract_context(self):
        # Header-only: the single .h carries inline definitions (a body + return Ctx) that
        # operate on the abstract FVulkanArchiveContext& (no archive templating).
        closure = ["VkSpecializationInfo", "VkSpecializationMapEntry"]
        h = gen.emit_header(self.reg, closure, [], "341")
        self.assertIn("inline FVulkanArchiveContext& operator<<(FVulkanArchiveContext& Ctx, VkSpecializationInfo& V)", h)
        self.assertIn("return Ctx;", h)
        self.assertNotIn("VULKANRHI_API", h)     # engine-agnostic; nothing exported
        self.assertNotIn("template <typename Ar>", h)  # runtime (virtual) polymorphism, not templates
        self.assertNotIn("CoreMinimal", h)        # no Unreal headers

    def test_skip_array_member(self):
        s = gen.Struct("VkMS", "struct", [], None, [
            gen.Member("pSampleMask", "VkSampleMask", 1, True, None, "latexmath:[x]", True, None)])
        self.reg.structs["VkMS"] = s
        out = gen.emit_member(s, s.members[0], self.reg)
        # Carries a LogError message naming the dropped member.
        self.assertIn('SerializeSkippedArray(Ctx, V.pSampleMask, "VkMS.pSampleMask:', out)

    def test_stype_member_validates(self):
        # sType is serialized, then checked against the registry's required value in both
        # directions (unset by caller on save / desynced stream on load).
        s = self.reg.structs["VkPipelineColorBlendStateCreateInfo"]
        m = next(mm for mm in s.members if mm.name == "sType")
        out = gen.emit_member(s, m, self.reg)
        self.assertIn("Ctx.SerializePod(V.sType); // [stype]", out)
        self.assertIn(
            "if (V.sType != VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO)", out)
        self.assertIn('Ctx.LogError("VkPipelineColorBlendStateCreateInfo: unexpected sType', out)

    def test_pnext_chain_reports_errors(self):
        chain = gen.emit_pnext_chain(self.reg, [], [])
        # Save: each dropped (non-allowlisted) node is reported with its sType.
        self.assertIn("dropped unrecognized pNext node (sType=%d)", chain)
        # Load: a non-zero unknown tag is corruption/version mismatch, not end-of-chain.
        self.assertIn("unknown pNext tag %u in stream", chain)
        self.assertIn("if (Tag != 0u)", chain)

    def test_required_latexmath_uses_altlen(self):
        # pCode-style: required latexmath len + a C-evaluable altlen -> counted array,
        # with sibling member names qualified by V.
        s = gen.Struct("VkSM", "struct", [], None, [
            gen.Member("codeSize", "size_t", 0, False, None, None, False, None),
            gen.Member("pCode", "uint32_t", 1, True, None,
                       "latexmath:[codeSize/4]", False, None, altlen="codeSize / 4")])
        self.reg.structs["VkSM"] = s
        self.assertEqual(gen.classify(s, s.members[1], self.reg), "latexmath_array")
        out = gen.emit_member(s, s.members[1], self.reg)
        self.assertIn("SerializePodArray(Ctx, V.pCode, (uint32_t)(V.codeSize / 4))", out)

    def test_optional_single_pod_pointer(self):
        # Pointer to a single POD scalar with no len (e.g. pDepthInputAttachmentIndex).
        s = gen.Struct("VkX", "struct", [], None, [
            gen.Member("pIndex", "uint32_t", 1, True, None, None, True, None)])
        self.reg.structs["VkX"] = s
        self.assertEqual(gen.classify(s, s.members[0], self.reg), "opt_pod")
        self.assertIn("SerializeOptionalPod(Ctx, V.pIndex)", gen.emit_member(s, s.members[0], self.reg))

    def test_string_array_pointer(self):
        # const char* const* with len "<count>,null-terminated" (e.g. ppEnabledLayerNames).
        s = gen.Struct("VkX", "struct", [], None, [
            gen.Member("enabledLayerCount", "uint32_t", 0, False, None, None, False, None),
            gen.Member("ppEnabledLayerNames", "char", 2, True, None,
                       "enabledLayerCount,null-terminated", False, None)])
        self.reg.structs["VkX"] = s
        self.assertEqual(gen.classify(s, s.members[1], self.reg), "string_array")
        self.assertIn("SerializeStringArray(Ctx, V.ppEnabledLayerNames, V.enabledLayerCount)",
                      gen.emit_member(s, s.members[1], self.reg))
        # A single-pointer null-terminated string is still a plain string, not an array.
        s2 = gen.Struct("VkY", "struct", [], None, [
            gen.Member("pName", "char", 1, True, None, "null-terminated", True, None)])
        self.reg.structs["VkY"] = s2
        self.assertEqual(gen.classify(s2, s2.members[0], self.reg), "string")

    def test_required_latexmath_without_altlen_raises(self):
        s = gen.Struct("VkBad", "struct", [], None, [
            gen.Member("pData", "uint32_t", 1, True, None, "latexmath:[x]", False, None)])
        self.reg.structs["VkBad"] = s
        with self.assertRaises(gen.GenError):
            gen.classify(s, s.members[0], self.reg)

    def test_non_const_pointer_member_is_cast(self):
        # Returned-only structs declare non-const pointer arrays (e.g.
        # VkPhysicalDeviceVulkan14Properties.pCopySrcLayouts); they are cast to bind to the
        # `const T*&` helpers, while const pointer members are passed as-is.
        s = gen.Struct("VkProps", "struct", [], None, [
            gen.Member("copySrcLayoutCount", "uint32_t", 0, False, None, None, True, None),
            gen.Member("pCopySrcLayouts", "VkImageLayout", 1, False, None, "copySrcLayoutCount",
                       True, None)])
        self.reg.structs["VkProps"] = s
        self.assertEqual(gen.classify(s, s.members[1], self.reg), "pod_array")
        out = gen.emit_member(s, s.members[1], self.reg)
        self.assertIn("SerializePodArray(Ctx, const_cast<const VkImageLayout*&>(V.pCopySrcLayouts), "
                      "V.copySrcLayoutCount)", out)

UNION_FIXTURE = """<registry>
  <types>
    <type category="struct" name="VkArm">
      <member><type>uint32_t</type><name>offset</name></member>
    </type>
    <type category="union" name="VkSrcData">
      <member selection="VK_SRC_A"><type>VkArm</type><name>a</name></member>
      <member selection="VK_SRC_B"><type>uint32_t</type><name>b</name></member>
    </type>
    <type category="struct" name="VkMapping">
      <member><type>uint32_t</type><name>src</name></member>
      <member selector="src"><type>VkSrcData</type><name>data</name></member>
    </type>
  </types>
</registry>"""

class TestSelectedUnion(unittest.TestCase):
    def setUp(self):
        self.reg = gen.parse_registry(UNION_FIXTURE)

    def test_parse_selector_and_selection(self):
        mapping = self.reg.structs["VkMapping"]
        self.assertEqual(mapping.members[1].selector, "src")
        union = self.reg.structs["VkSrcData"]
        self.assertEqual(union.category, "union")
        self.assertEqual(union.members[0].selection, "VK_SRC_A")
        self.assertEqual(union.members[1].selection, "VK_SRC_B")

    def test_classify_selected_union(self):
        mapping = self.reg.structs["VkMapping"]
        self.assertEqual(gen.classify(mapping, mapping.members[1], self.reg), "selected_union")

    def test_selectorless_union_member_raises(self):
        s = gen.Struct("VkNoSel", "struct", [], None, [
            gen.Member("u", "VkSrcData", 0, False, None, None, False, None)])
        self.reg.structs["VkNoSel"] = s
        with self.assertRaises(gen.GenError):
            gen.classify(s, s.members[0], self.reg)

    def test_union_pointer_raises(self):
        s = gen.Struct("VkPtrU", "struct", [], None, [
            gen.Member("pU", "VkSrcData", 1, True, None, None, True, None,
                       selector="src")])
        self.reg.structs["VkPtrU"] = s
        with self.assertRaises(gen.GenError):
            gen.classify(s, s.members[0], self.reg)

    def test_closure_pulls_union_and_arms(self):
        closure = gen.compute_closure(self.reg, ["VkMapping"], [])
        self.assertIn("VkSrcData", closure)
        self.assertIn("VkArm", closure)  # struct arm reached through the union

    def test_closure_rejects_union_with_unselected_arm(self):
        self.reg.structs["VkSrcData"].members[1].selection = None
        with self.assertRaises(gen.GenError):
            gen.compute_closure(self.reg, ["VkMapping"], [])

    def test_emit_member_uses_discriminator(self):
        mapping = self.reg.structs["VkMapping"]
        out = gen.emit_member(mapping, mapping.members[1], self.reg)
        self.assertIn("SerializeUnion(Ctx, V.data, (uint32_t)V.src)", out)

    def test_emit_member_selector_after_union_raises(self):
        s = gen.Struct("VkRev", "struct", [], None, [
            gen.Member("data", "VkSrcData", 0, False, None, None, False, None, selector="src"),
            gen.Member("src", "uint32_t", 0, False, None, None, False, None)])
        self.reg.structs["VkRev"] = s
        with self.assertRaises(gen.GenError):
            gen.emit_member(s, s.members[0], self.reg)

    def test_emit_union_switch(self):
        out = gen.emit_union(self.reg.structs["VkSrcData"], self.reg)
        self.assertIn("SerializeUnion(FVulkanArchiveContext& Ctx, VkSrcData& V, uint32_t Selector)", out)
        self.assertIn("case VK_SRC_A: Ctx << V.a; break;", out)
        self.assertIn("case VK_SRC_B: Ctx.SerializePod(V.b); break;", out)
        # Unknown selector: serialize nothing (symmetric both directions) but report it.
        self.assertIn("unknown selector value %u; union left unserialized", out)

    def test_header_declares_and_defines_union(self):
        closure = gen.compute_closure(self.reg, ["VkMapping"], [])
        h = gen.emit_header(self.reg, closure, [], "341")
        self.assertIn("inline void SerializeUnion(FVulkanArchiveContext& Ctx, VkSrcData& V, uint32_t Selector);", h)
        # No operator<< is emitted for the union itself.
        self.assertNotIn("operator<<(FVulkanArchiveContext& Ctx, VkSrcData& V)", h)

class TestEndToEnd(unittest.TestCase):
    @unittest.skipUnless(os.path.isfile(REAL_XML), "vk.xml not present")
    def test_generate_real_registry(self):
        with open(REAL_XML, "r", encoding="utf-8") as f:
            reg = gen.parse_registry(f.read())
        header = gen.generate(reg)
        # The primary root must be defined (inline) in the header-only unit.
        self.assertIn("operator<<(FVulkanArchiveContext& Ctx, VkGraphicsPipelineCreateInfo& V)", header)
        # A known sub-struct reachable via members must appear (closure works).
        self.assertIn("VkPipelineColorBlendStateCreateInfo& V)", header)
        # The FSR pNext node from the allowlist must be wired into the dispatch.
        self.assertIn("VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR", header)
        # The core Vulkan 1.1-1.4 feature/property structures (what r.Vulkan.UseCoreStructs
        # chains onto VkDeviceCreateInfo / VkPhysicalDeviceProperties2) are serializable and
        # wired into the pNext dispatch.
        self.assertIn("operator<<(FVulkanArchiveContext& Ctx, VkPhysicalDeviceFeatures2& V)", header)
        for version in ("1_1", "1_2", "1_3", "1_4"):
            self.assertIn(f"VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_{version}_FEATURES", header)
            self.assertIn(f"VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_{version}_PROPERTIES", header)
        # No silent gaps: generation must not raise.
        self.assertTrue(len(header) > 5000)

if __name__ == "__main__":
    unittest.main()
