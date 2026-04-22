// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaMemory.h"
#include "UbaNinjaStringPool.h"
#include <deque>

namespace uba
{
	template<typename Value, typename Alloc = Allocator<Value>>
	using Deque = std::deque<Value, Alloc>;

	class Logger;

	// Fast ninja file parser optimized for large build files
	// Uses integer string IDs instead of raw pointers for performance (like Ninja)
	struct NinjaPool
	{
		u32 name = StringId_Empty;
		u32 depth = 0;
	};

	struct NinjaRule
	{
		u32 name = StringId_Empty;
		u32 command = StringId_Empty;
		u32 description = StringId_Empty;
		u32 depfile = StringId_Empty;
		u32 deps = StringId_Empty; // "gcc", "msvc", or empty
		u32 rspfile = StringId_Empty;
		u32 rspfile_content = StringId_Empty;
		u32 pool = StringId_Empty;
		bool restat = false;
		bool generator = false;
	};

	struct NinjaBuildEdge
	{
		NinjaBuildEdge() = default;
		NinjaBuildEdge(NinjaBuildEdge&&) = default;
		Vector<u32> outputs;
		Vector<u32> implicitOutputs; // After | on output side (e.g. build out | foo.lib: link ...)
		Vector<u32> inputs;
		Deque<u32> implicitDeps;   // After | on input side
		Deque<u32> orderOnlyDeps;  // After || - use Deque to avoid reallocations
		u32 ruleName = StringId_Empty;
		UnorderedMap<u32, u32> variables; // Edge-specific variable overrides (name ID -> value ID)
		u32 edgeIndex = ~0u; // Index in parsed order for dependency tracking
		u32 scopeId = 0; // File scope ID for variable lookup (0 = main/global scope)
	};

	// Callback for streaming edge processing during parsing
	using EdgeParsedCallback = void(*)(void* userData, u32 edgeIndex, const NinjaBuildEdge& edge);

	class NinjaParser
	{
	public:
		NinjaParser(MemoryBlock& memoryBlock);

		bool Parse(Logger& logger, const tchar* filename);

		// Set callback to be called for each edge as it's parsed (for streaming)
		void SetEdgeParsedCallback(EdgeParsedCallback callback, void* userData)
		{
			m_edgeParsedCallback = callback;
			m_edgeCallbackUserData = userData;
		}

		const Vector<NinjaRule>& GetRules() const { return m_rules; }
		const Vector<NinjaBuildEdge>& GetEdges() const { return m_edges; }
		const UnorderedMap<u32, u32>& GetVariables() const { return m_globalVars; }
		const Vector<u32>& GetDefaults() const { return m_defaults; }
		const UnorderedMap<u32, u32>& GetRuleMap() const { return m_ruleMap; }
		const Vector<NinjaPool>& GetPools() const { return m_pools; }
		const StringPool& GetStringPool() const { return m_stringPool; }

		// Optimized expansion - write directly to output buffer to avoid allocations
		// Expands to tchar* for UBA (converts char* to wchar on Windows)
		void ExpandCommand(const NinjaBuildEdge& edge, Vector<char>& out, Vector<char>& tempBuffer);
		void ExpandVariables(const char* str, u32 len, Vector<char>& out, const UnorderedMap<u32, u32>* edgeVars = nullptr, u32 scopeId = 0, u32 skipVarId = StringId_Empty, bool shellEscapeDollarSpace = false);

		u64 GetParseTimeMs() const { return m_parseTimeMs; }
		u32 GetLineCount() const { return m_lineCount; }

	private:
		struct ParseContext
		{
			Logger& logger;
			const char* data;
			u64 size;
			u64 pos;
			u32 line;
			u32 workingDirId;  // String ID of working directory
			u32 scopeId;       // Current scope ID (0 = global, >0 = subninja)
			Vector<char> continuationBuf; // Scratch buffer for $ line-continuation merging; reused across calls (clear() keeps capacity)
		};

		bool ParseFile(Logger& logger, const tchar* filename, u32 scopeId = 0);
		bool ParseImpl(ParseContext& ctx);
		bool ParseRule(ParseContext& ctx, const char* line, u32 lineLen);
		bool ParseBuild(ParseContext& ctx, const char* line, u32 lineLen);
		bool ParseVariable(ParseContext& ctx, const char* line, u32 lineLen);
		bool ParseDefault(ParseContext& ctx, const char* line, u32 lineLen);
		bool ParsePool(ParseContext& ctx, const char* line, u32 lineLen);
		bool ParseInclude(ParseContext& ctx, const char* line, u32 lineLen);
		bool ParseSubninja(ParseContext& ctx, const char* line, u32 lineLen);

		bool ReadLine(ParseContext& ctx, const char*& outLine, u32& outLen);
		bool ReadIndentedLines(ParseContext& ctx, UnorderedMap<u32, u32>& vars);
		void SkipWhitespace(const char*& p, const char* end);
		void SplitPaths(const char* str, u32 len, Vector<u32>& out);

		// Reference to shared MemoryBlock (owned by caller)
		MemoryBlock& m_memoryBlock;

		// String pool for interning all strings with integer IDs
		StringPool m_stringPool;

		Vector<NinjaRule> m_rules;
		Vector<NinjaBuildEdge> m_edges;
		Vector<NinjaPool> m_pools;
		UnorderedMap<u32, u32> m_globalVars;  // global variables (scope 0)
		Vector<UnorderedMap<u32, u32>> m_scopeVars;  // file-scoped variables per subninja (indexed by scopeId-1)
		Vector<u32> m_defaults;               // default target IDs
		UnorderedMap<u32, u32> m_ruleMap;     // rule name ID -> index
		UnorderedMap<u32, u32> m_poolMap;     // pool name ID -> index

		// Pre-interned string IDs for common names — initialized once in ctor,
		// avoiding repeated Intern() hash lookups in hot paths.
		u32 m_commandId;
		u32 m_descriptionId;
		u32 m_depfileId;
		u32 m_depsId;
		u32 m_rspfileId;
		u32 m_rspfile_contentId;
		u32 m_poolId;
		u32 m_restatId;
		u32 m_generatorId;
		u32 m_depthId;
		u32 m_inId;
		u32 m_outId;

		// Reusable scratch buffer — avoids repeated alloc/free in hot paths.
		// m_tokenBuffer: shared by ParseBuild and SplitPaths (never called concurrently).
		Vector<char> m_tokenBuffer;

		// Streaming callback (called for each edge as it's parsed)
		EdgeParsedCallback m_edgeParsedCallback = nullptr;
		void* m_edgeCallbackUserData = nullptr;

		u64 m_parseTimeMs = 0;
		u32 m_lineCount = 0;
		u32 m_buildRootDirId = StringId_Empty;  // Directory of top-level build.ninja; subninja paths are relative to this
	};
}
