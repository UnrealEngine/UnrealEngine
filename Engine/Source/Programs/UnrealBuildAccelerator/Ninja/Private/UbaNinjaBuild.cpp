// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaNinjaBuild.h"
#include "UbaCacheClient.h"
#include "UbaFile.h"
#include "UbaLogger.h"
#include "UbaNinjaChromiumWorkarounds.h"
#include "UbaNinjaParser.h"
#include "UbaScheduler.h"
#include "UbaSessionServer.h"
#include "UbaSynchronization.h"
#include "UbaWorkManager.h"
#include <algorithm>
#include <atomic>

namespace uba
{
	// Forward declare
	static bool SplitCommand(const TString& fullCommand, TString& outExecutable, TString& outArguments);

	bool ParseNinjaFile(LoggerWithWriter& logger, NinjaParser& parser,
	                    const tchar* ninjaFile, const Vector<TString>& specifiedTargets,
	                    NinjaParseState& outState)
	{
		const auto& stringPool = parser.GetStringPool();

		outState.phonyId = const_cast<StringPool&>(stringPool).Intern("phony", 5);

		// Intern target names before parsing so their IDs exist in the string pool
		Vector<char> targetUtf8;
		if (!specifiedTargets.empty())
		{
			logger.Detail(TC("Building %u specified targets"), u32(specifiedTargets.size()));
			for (const auto& target : specifiedTargets)
			{
				targetUtf8.clear();
				for (u32 i = 0; i < target.length(); ++i)
					targetUtf8.push_back((char)(u8)target[i]);
				u32 targetId = const_cast<StringPool&>(stringPool).Intern(targetUtf8.data(), u32(targetUtf8.size()));
				if (targetId >= outState.wantedOutputs.size())
					outState.wantedOutputs.resize(targetId + 1, 0);
				outState.wantedOutputs[targetId] = 1;
			}
		}
		// else: no targets specified — resolve after parsing using the file's default statement

		outState.outputToEdge.reserve(131072);
		outState.edgesToBuildFlags.reserve(65536);
		outState.edgeToProcessIndex.reserve(65536);

		parser.SetEdgeParsedCallback([](void* userData, u32 edgeIndex, const NinjaBuildEdge& edge)
		{
			auto& state = *static_cast<NinjaParseState*>(userData);
			if (edgeIndex >= state.edgesToBuildFlags.size())
			{
				state.edgesToBuildFlags.resize(edgeIndex + 1, 0);
				state.edgeToProcessIndex.resize(edgeIndex + 1, ~0u);
			}
			for (u32 outputId : edge.outputs)
			{
				if (outputId >= state.outputToEdge.size())
				{
					u32 newSize = outputId + 1;
					state.outputToEdge.resize(newSize, ~0u);
					if (state.wantedOutputs.size() < newSize)
						state.wantedOutputs.resize(newSize, 0);
				}
				state.outputToEdge[outputId] = edgeIndex;
			}
		}, &outState);

		logger.Detail(TC(""));
		logger.Detail(TC("Parsing ninja file: %s"), ninjaFile);

		u64 parseStartTime = GetTime();
		if (!parser.Parse(logger, ninjaFile))
		{
			logger.Error(TC("Failed to parse ninja file"));
			return false;
		}
		u64 parseTime = GetTime() - parseStartTime;
		logger.Detail(TC("Parse completed in %s"), TimeToText(parseTime).str);
		logger.Detail(TC("  Lines: %u"), parser.GetLineCount());
		logger.Detail(TC("  Edges: %u"), u32(parser.GetEdges().size()));

		// Warn about generator edges (e.g. "build build.ninja: configure" with generator = 1).
		// Real ninja re-runs these to regenerate the build file before proceeding; UbaNinja skips them.
		// Fast path: collect generator rule name IDs from the small rules list first (typically ~100
		// entries). Only if any exist do we scan the much larger edges list — and even then with a
		// plain integer comparison per edge, not a hash lookup. In practice UE builds have zero
		// generator rules so the edge scan is skipped entirely.
		{
			const auto& rules = parser.GetRules();
			// Collect generator rule name IDs — usually empty.
			u32 generatorRuleIds[16];
			u32 generatorRuleCount = 0;
			for (const auto& rule : rules)
				if (rule.generator && generatorRuleCount < 16)
					generatorRuleIds[generatorRuleCount++] = rule.name;

			if (generatorRuleCount > 0)
			{
				for (const auto& edge : parser.GetEdges())
				{
					bool found = false;
					for (u32 i = 0; i < generatorRuleCount; ++i)
						if (edge.ruleName == generatorRuleIds[i]) { found = true; break; }
					if (!found)
						continue;

					// Find the matching rule to get its name and command for the message.
					const NinjaRule* matchedRule = nullptr;
					for (const auto& rule : rules)
						if (rule.name == edge.ruleName) { matchedRule = &rule; break; }
					if (!matchedRule) continue;

					StringBuffer<256> ruleName;
					ruleName.Append(stringPool.GetCStr(matchedRule->name));
					StringBuffer<256> command;
					command.Append(stringPool.GetCStr(matchedRule->command));
					StringBuffer<512> output;
					if (!edge.outputs.empty())
						output.Append(stringPool.GetCStr(edge.outputs[0]));
					logger.Warning(TC("Skipping generator rule '%s' (output: '%s', command: '%s'). Ninja would re-run this to regenerate the build file."),
						ruleName.data, output.data, command.data);
				}
			}
		}

		// Resolve default targets now that the file is parsed.
		// Real ninja uses the 'default' statement when no targets are specified;
		// only fall back to building everything if the file has no default statement.
		if (specifiedTargets.empty())
		{
			const auto& defaults = parser.GetDefaults();
			if (!defaults.empty())
			{
				logger.Detail(TC("No targets specified, using %u default target(s) from build.ninja"), u32(defaults.size()));
				for (u32 defaultId : defaults)
				{
					if (defaultId >= outState.wantedOutputs.size())
						outState.wantedOutputs.resize(defaultId + 1, 0);
					outState.wantedOutputs[defaultId] = 1;
				}
			}
			else
			{
				logger.Detail(TC("No targets specified and no default statement, building everything"));
				outState.wantAll = true;
			}
		}

		return true;
	}

	bool EnqueueCommands(LoggerWithWriter& logger, NinjaParser& parser, Scheduler& scheduler,
	                     NinjaParseState& state, StringView workingDir,
	                     bool rebuild, bool cleanOnly, bool noShowIncludes,
	                     bool dryRun, const tchar* yamlFile, u32 cacheBucketId, bool forceRemote)
	{
		// Aliases so the rest of the function body is unchanged
		auto& outputToEdge       = state.outputToEdge;
		auto& edgesToBuildFlags  = state.edgesToBuildFlags;
		auto& edgeToProcessIndex = state.edgeToProcessIndex;
		auto& wantedOutputs      = state.wantedOutputs;
		const u32 phonyId        = state.phonyId;

		const auto& stringPool = parser.GetStringPool();
		const auto& edges      = parser.GetEdges();

		// After parsing the string pool is frozen (reads only).
		// ExpandCommand/ExpandVariables are thread-safe: StringPool::Intern is Futex-protected
		// and ExpandVariables no longer writes to any shared state.

		bool wantAll = state.wantAll;

		u64 totalStartTime = GetTime();
		u64 queueStartTime = GetTime();

		// Mark which edges need to be built
		if (wantAll)
		{
			for (u32 i = 0; i < u32(edges.size()); ++i)
				edgesToBuildFlags[i] = 1;
		}
		else
		{
			// BFS backward from target outputs to find all needed edges
			Vector<u32> edgesToVisit;
			edgesToVisit.reserve(edges.size() / 4);

			for (u32 outputId = 0; outputId < wantedOutputs.size(); ++outputId)
			{
				if (!wantedOutputs[outputId] || outputId >= outputToEdge.size())
					continue;
				u32 edgeIdx = outputToEdge[outputId];
				if (edgeIdx != ~0u && edgeIdx < edgesToBuildFlags.size() && !edgesToBuildFlags[edgeIdx])
				{
					edgesToBuildFlags[edgeIdx] = 1;
					edgesToVisit.push_back(edgeIdx);
				}
			}

			logger.Detail(TC("Finding needed edges (BFS from %u targets)..."), u32(edgesToVisit.size()));

			for (u32 visitIdx = 0; visitIdx < edgesToVisit.size(); ++visitIdx)
			{
				u32 edgeIdx = edgesToVisit[visitIdx];
				const auto& edge = edges[edgeIdx];
				auto markProducer = [&](u32 inputId)
				{
					if (inputId < outputToEdge.size())
					{
						u32 producerIdx = outputToEdge[inputId];
						if (producerIdx != ~0u && producerIdx < edgesToBuildFlags.size() && !edgesToBuildFlags[producerIdx])
						{
							edgesToBuildFlags[producerIdx] = 1;
							edgesToVisit.push_back(producerIdx);
						}
					}
				};
				for (u32 id : edge.inputs)       markProducer(id);
				for (u32 id : edge.implicitDeps)  markProducer(id);
				for (u32 id : edge.orderOnlyDeps) markProducer(id);
			}

			logger.Detail(TC("Marked %u needed edges"), u32(edgesToVisit.size()));
		}

		WorkManager& workManager = scheduler.GetSession().GetWorkManager();

		// Clean outputs for -rebuild and -clean modes
		if (rebuild || cleanOnly)
		{
			logger.Detail(TC("Deleting output files"));
			u64 cleanStart = GetTime();

			auto deleteOutput = [&](u32 outputId)
			{
				CharStringView rel = stringPool.GetString(outputId);
				if (rel.length == 0)
					return;

				// Combine workingDir + relative output path
				StringBuffer<> combined;
				combined.Append(workingDir).EnsureEndsWithSlash();
				for (u32 j = 0; j < rel.length; ++j)
				{
					char c = rel.data[j];
					combined.Append((tchar)(u8)(c == '/' ? PathSeparator : c));
				}

				// Normalize (resolve ../ segments) and delete
				tchar fullPath[4096];
				if (!GetFullPathNameW(combined.data, sizeof_array(fullPath), fullPath, nullptr))
					return;

				u32 attr = GetFileAttributesW(fullPath);
				if (attr == INVALID_FILE_ATTRIBUTES || IsDirectory(attr))
					return;

				DeleteFileW(fullPath);
			};

			Atomic<u32> deletedEdges = 0;

			for (u32 i = 0; i < u32(edges.size()); ++i)
			{
				if (!edgesToBuildFlags[i] || edges[i].ruleName == phonyId)
					continue;
				workManager.AddWork([&, i](const WorkContext&)
					{
						for (u32 id : edges[i].outputs)
							deleteOutput(id);
						for (u32 id : edges[i].implicitOutputs)
							deleteOutput(id);
						++deletedEdges;
					}, 1, TC("NinjaFlush"));
			}
			workManager.DoWork(1000000);
			workManager.FlushWork();

			logger.Detail(TC("Cleaned outputs for %u edges in %s"), deletedEdges.load(), TimeToText(GetTime() - cleanStart).str);

			if (cleanOnly)
				return true;
		}

		// ============================================================
		// Priority weights (computed before Pass 1 so we can sort)
		// ============================================================
		// Each non-phony edge gets a weight = 1 + sum of weights of all
		// direct consumers. This means weight[e] approximates the total
		// number of edges that transitively depend on e. Pass 1 enqueues
		// edges in descending weight order so the scheduler always
		// unblocks the most downstream work first.
		//
		// Algorithm: propagate in reverse topological order (consumers
		// before producers). We cannot rely on ninja file order since GN
		// does not guarantee topological ordering of rules in the file.
		// Instead we do an explicit topological sort via DFS.
		//
		//   weight[e]        = 1 + remainingWork[e]
		//   remainingWork[p] += weight[e]   (sum over all consumers of p)
		// Phony edges are transparent: weight propagation follows through them.
		// ============================================================
		u32 edgeCount = u32(edges.size());

		// topoOrder is populated by the Kahn's traversal below in consumer-first order
		// (final outputs first, leaf source-only edges last). The out-of-date check uses
		// this reversed (producer-first) to propagate dirty status top-down.
		Vector<u32> topoOrder;
		topoOrder.reserve(edgeCount);

		Vector<float> edgeWeights(edgeCount, 1.0f);
		{
			// Full-graph Kahn's topological sort including phony nodes as transparent weight
			// passers. Eliminates all per-consumer phony DFS overhead. Phony nodes accumulate
			// and forward weight to their producers without adding +1 themselves.
			// Weights may overcount when multiple paths exist from consumer to producer,
			// but ordering quality is still good since overcounted edges rank even higher.

			Vector<u32> inDegree(edgeCount, 0);
			for (u32 i = 0; i < edgeCount; ++i)
			{
				if (!edgesToBuildFlags[i]) continue;
				auto addDep = [&](u32 inputId)
				{
					if (inputId >= outputToEdge.size()) return;
					u32 p = outputToEdge[inputId];
					if (p == ~0u || p >= edgeCount || !edgesToBuildFlags[p]) return;
					inDegree[p]++;
				};
				for (u32 id : edges[i].inputs)        addDep(id);
				for (u32 id : edges[i].implicitDeps)  addDep(id);
				for (u32 id : edges[i].orderOnlyDeps) addDep(id);
			}

			Vector<u32> queue;
			queue.reserve(edgeCount);
			for (u32 i = 0; i < edgeCount; ++i)
				if (edgesToBuildFlags[i] && inDegree[i] == 0)
					queue.push_back(i);

			Vector<float> accumulated(edgeCount, 0.0f);
			while (!queue.empty())
			{
				u32 cur = queue.back(); queue.pop_back();
				topoOrder.push_back(cur);
				bool isPhony = edges[cur].ruleName == phonyId;
				float w = isPhony ? accumulated[cur] : (1.0f + accumulated[cur]);
				if (!isPhony) edgeWeights[cur] = w;

				auto propagate = [&](u32 inputId)
				{
					if (inputId >= outputToEdge.size()) return;
					u32 p = outputToEdge[inputId];
					if (p == ~0u || p >= edgeCount || !edgesToBuildFlags[p]) return;
					accumulated[p] += w;
					if (--inDegree[p] == 0)
						queue.push_back(p);
				};
				for (u32 id : edges[cur].inputs)        propagate(id);
				for (u32 id : edges[cur].implicitDeps)  propagate(id);
				for (u32 id : edges[cur].orderOnlyDeps) propagate(id);
			}
		}

		// ============================================================
		// Out-of-date check
		#if 0
		// ============================================================
		// For each edge that BFS/wantAll selected, determine whether it
		// actually needs rebuilding. An edge is up-to-date when:
		//   1. All its declared outputs exist, AND
		//   2. No declared input has a last-write time newer than the
		//      oldest output's last-write time, AND
		//   3. None of its build-graph producers are dirty.
		//
		// DirectoryTableHolder is used so each directory on disk is
		// scanned at most once via TraverseDir; subsequent file lookups
		// in the same directory are O(1) in-memory hash-table reads.
		// ============================================================
		u32 skippedAsUpToDate = 0;
		if (!rebuild && !dryRun && !cleanOnly)
		{
			u64 dirtyStart = GetTime();

			DirectoryTableHolder dirTable(logger.m_writer);

			// Per-edge clean flag (1 = tentatively up-to-date, 0 = must rebuild)
			Vector<u8> clean(edgeCount, 0);

			// Shared path buffers for the sequential dirty-check loop.
			StringBuffer<512> relBuf, absBuf;
			StringBuffer<512> dirBuf;

			// Returns the last-write time of the file identified by stringId,
			// or 0 if the file does not exist or has no valid mtime.
			// The containing directory is populated into dirTable on first access
			// for each unique directory; subsequent lookups are O(1).
			auto getMtime = [&](u32 stringId) -> u64
			{
				CharStringView rel = stringPool.GetString(stringId);
				relBuf.Clear().Append(rel.data, rel.length);
				FixPath(absBuf.Clear(), StringView(relBuf.data, relBuf.count), workingDir);

				const tchar* lastSlash;
				StringKey dirKey;
				if (!GetDirKey(dirKey, dirBuf.Clear(), lastSlash, StringView(absBuf.data, absBuf.count)))
					return 0;

				dirTable.WriteDirectoryEntries(dirKey, StringView(dirBuf.data, dirBuf.count));

				DirTableOffset offset;
				if (dirTable.m_directoryTable.EntryExists(
						StringView(absBuf.data, absBuf.count), false, &offset) != DirectoryTable::Exists_Yes)
					return 0;

				DirectoryTable::EntryInformation info;
				dirTable.m_directoryTable.GetEntryInformation(info, offset);
				return info.lastWrite;
			};

			// Pass A: independent per-edge mtime check.
			for (u32 edgeIdx = 0; edgeIdx < edgeCount; ++edgeIdx)
			{
				if (!edgesToBuildFlags[edgeIdx]) continue;
				const auto& edge = edges[edgeIdx];
				if (edge.ruleName == phonyId) { clean[edgeIdx] = 1; continue; }

				// If no outputs are declared (unusual for non-phony), always rebuild.
				if (edge.outputs.empty() && edge.implicitOutputs.empty()) continue;

				// Find the minimum mtime across all outputs. Set to 0 if any is absent.
				// minOutMtime stays ~u64(0) only until the first output is examined.
				u64 minOutMtime = ~u64(0);
				for (u32 id : edge.outputs)
				{
					u64 t = getMtime(id);
					if (!t) { minOutMtime = 0; break; }
					if (t < minOutMtime) minOutMtime = t;
				}
				if (minOutMtime) // skip if an explicit output was already missing (minOutMtime==0)
					for (u32 id : edge.implicitOutputs)
					{
						u64 t = getMtime(id);
						if (!t) { minOutMtime = 0; break; }
						if (t < minOutMtime) minOutMtime = t;
					}

				// minOutMtime == 0  → at least one output is missing → dirty.
				// minOutMtime == ~u64(0) cannot happen here because we checked hasOutputs above
				// and the loops above would have updated it to a real timestamp.
				if (!minOutMtime) continue; // Missing output → dirty

				// Dirty if any declared input is newer than the oldest output.
				bool inputNewer = false;
				for (u32 id : edge.inputs)
				{
					u64 t = getMtime(id);
					if (t > minOutMtime) { inputNewer = true; break; }
				}
				if (!inputNewer)
					for (u32 id : edge.implicitDeps)
					{
						u64 t = getMtime(id);
						if (t > minOutMtime) { inputNewer = true; break; }
					}

				if (!inputNewer) clean[edgeIdx] = 1;
			}

			// Pass B: propagate dirty status from producers to consumers.
			// topoOrder is consumer-first (Kahn's traversal). Iterating in reverse
			// gives producer-first order, guaranteeing each edge's producers are
			// evaluated before the edge itself.
			for (auto it = topoOrder.rbegin(); it != topoOrder.rend(); ++it)
			{
				u32 edgeIdx = *it;
				if (!edgesToBuildFlags[edgeIdx] || !clean[edgeIdx]) continue;

				const auto& edge = edges[edgeIdx];
				auto hasDirtyProducer = [&](u32 inputId) -> bool
				{
					if (inputId >= outputToEdge.size()) return false;
					u32 p = outputToEdge[inputId];
					if (p == ~0u || p >= edgeCount || !edgesToBuildFlags[p]) return false;
					return !clean[p];
				};

				for (u32 id : edge.inputs)
					if (hasDirtyProducer(id)) { clean[edgeIdx] = 0; break; }
				if (clean[edgeIdx])
					for (u32 id : edge.implicitDeps)
						if (hasDirtyProducer(id)) { clean[edgeIdx] = 0; break; }
			}

			// Suppress build for edges confirmed up-to-date.
			for (u32 i = 0; i < edgeCount; ++i)
			{
				if (edgesToBuildFlags[i] && clean[i])
				{
					edgesToBuildFlags[i] = 0;
					++skippedAsUpToDate;
				}
			}

			u32 dirtyCount = 0;
			for (u32 i = 0; i < edgeCount; ++i)
				if (edgesToBuildFlags[i] && edges[i].ruleName != phonyId)
					++dirtyCount;

			logger.Detail(TC("Up-to-date check: %u dirty, %u skipped (%s)"),
				dirtyCount, skippedAsUpToDate, TimeToText(GetTime() - dirtyStart).str);
		}
		#endif

		// YAML export support
		struct YamlEntry
		{
			TString executable;
			TString arguments;
			TString workingDir;
			TString description;
			float   weight             = 1.0f;
			bool    canExecuteRemotely = true;
			bool    canDetour          = true;
			Vector<u32> dependencies; // processIdx values
		};
		Vector<YamlEntry> yamlEntries;
		u32 baseProcessIdx = ~0u;

		// Pass 1 - reserve a scheduler slot for every needed non-phony edge.
		// Enqueue in descending critical-path-weight order so the scheduler
		// (which scans from the lowest process index) picks the most critical
		// work first. All edgeToProcessIndex entries are set before Pass 2.
		{
			// Build sorted index list: highest weight first.
			Vector<u32> sortedEdges;
			sortedEdges.reserve(u32(edges.size()));
			for (u32 i = 0; i < u32(edges.size()); ++i)
				if (edgesToBuildFlags[i] && edges[i].ruleName != phonyId)
					sortedEdges.push_back(i);
			std::sort(sortedEdges.begin(), sortedEdges.end(), [&](u32 a, u32 b) {
				return edgeWeights[a] > edgeWeights[b];
			});
			if (yamlFile && !sortedEdges.empty())
				yamlEntries.resize(sortedEdges.size());
			for (u32 i : sortedEdges)
			{
				u32 processIdx = scheduler.EnqueueSuspendedProcess();
				if (yamlFile && baseProcessIdx == ~0u)
					baseProcessIdx = processIdx;
				edgeToProcessIndex[i] = processIdx;
			}
			logger.Detail(TC("Reserved %u process slots"), u32(sortedEdges.size()));
		}

		// Intern the special variable names used in rsp expansion.
		// Must not be static: a second parser in the same process would reuse these IDs
		// against a different StringPool. Intern() on existing entries is O(1) anyway.
		u32 phonyIdLocal      = phonyId;
		u32 inIdLocal         = const_cast<StringPool&>(stringPool).Intern("in", 2);
		u32 in_newlineIdLocal = const_cast<StringPool&>(stringPool).Intern("in_newline", 10);
		u32 outIdLocal        = const_cast<StringPool&>(stringPool).Intern("out", 3);

		// Pass 2 - dispatch a work item for each needed non-phony edge.
		// ALL per-edge work (ExpandCommand, strip, SplitCommand, rsp expansion, description,
		// dep walk, ResumeQueuedProcess) runs inside the work item on WorkManager threads.
		// Thread safety: StringPool::Intern is Futex-protected; ExpandVariables is read-only.
		std::atomic<u32> processedCount{0};
		std::atomic<u32> skippedCount{0};

		DirectoryCache dirCache;

		for (u32 edgeIdx = 0; edgeIdx < u32(edges.size()); ++edgeIdx)
		{
			if (!edgesToBuildFlags[edgeIdx])
				continue;

			if (edges[edgeIdx].ruleName == phonyIdLocal)
			{
				skippedCount++;
				continue;
			}

			u32 processIdx = edgeToProcessIndex[edgeIdx];

			workManager.AddWork([
				edgeIdx, processIdx,
				workingDir,
				noShowIncludes, dryRun,
				phonyId = phonyIdLocal,
				inId = inIdLocal, in_newlineId = in_newlineIdLocal, outId = outIdLocal,
				&edges, &outputToEdge, &edgesToBuildFlags, &edgeToProcessIndex,
				&parser, &stringPool, &scheduler, &logger, &dirCache,
				&processedCount, &skippedCount,
			yamlFile, &yamlEntries, baseProcessIdx, cacheBucketId, forceRemote
			](const WorkContext&) mutable
			{
				const auto& edge = edges[edgeIdx];

				// Expand command (StringPool::Intern is Futex-protected -> thread-safe)
				Vector<char> fullCommandBuffer, tempBuffer;
				parser.ExpandCommand(edge, fullCommandBuffer, tempBuffer);

				if (fullCommandBuffer.empty())
				{
					skippedCount++;
					return;
				}

				// Strip /showIncludes if requested
				if (noShowIncludes)
				{
					const char* pattern = "/showIncludes";
					u32 patternLen = 13;
					u32 writePos = 0;
					for (u32 readPos = 0; readPos < fullCommandBuffer.size(); )
					{
						if (readPos + patternLen <= fullCommandBuffer.size() &&
							memcmp(&fullCommandBuffer[readPos], pattern, patternLen) == 0)
						{
							while (readPos < fullCommandBuffer.size() && fullCommandBuffer[readPos] != ' ')
								++readPos;
							if (readPos < fullCommandBuffer.size() && fullCommandBuffer[readPos] == ' ')
								++readPos;
						}
						else
						{
							fullCommandBuffer[writePos++] = fullCommandBuffer[readPos++];
						}
					}
					fullCommandBuffer.resize(writePos);
				}

				// Widen to tchar
				TString fullCommand;
				fullCommand.resize(fullCommandBuffer.size());
				for (u32 ci = 0, cn = u32(fullCommandBuffer.size()); ci < cn; ++ci)
					fullCommand[ci] = (tchar)(u8)fullCommandBuffer[ci];

				TString executable, arguments;
				if (!SplitCommand(fullCommand, executable, arguments))
				{
					skippedCount++;
					return;
				}

				if (IsWindows && executable.find_first_of('~') != TString::npos)
				{
					tchar buffer[1024];
					GetLongPathNameW(executable.c_str(), buffer, sizeof_array(buffer));
					executable = buffer;
				}

				// Expand response file
				TString      rspFullPath;
				Vector<char> rspContent;
				if (!dryRun)
				{
					auto ruleIt = parser.GetRuleMap().find(edge.ruleName);
					if (ruleIt != parser.GetRuleMap().end())
					{
						const auto& rule = parser.GetRules()[ruleIt->second];
						if (rule.rspfile != StringId_Empty && rule.rspfile_content != StringId_Empty)
						{
							UnorderedMap<u32, u32> rspVars = edge.variables;

							Vector<char> inputsStr, inputsNewlineStr, outputsStr, rspfilePathBuffer;
							for (u32 i = 0; i < edge.inputs.size(); ++i)
							{
								CharStringView input = stringPool.GetString(edge.inputs[i]);
								if (i > 0) { inputsStr.push_back(' '); inputsNewlineStr.push_back('\n'); }
								inputsStr.insert(inputsStr.end(), input.data, input.data + input.length);
								inputsNewlineStr.insert(inputsNewlineStr.end(), input.data, input.data + input.length);
							}
							if (!inputsStr.empty())
								rspVars[inId] = const_cast<StringPool&>(stringPool).InternThreadSafe(inputsStr.data(), u32(inputsStr.size()));
							if (!inputsNewlineStr.empty())
								rspVars[in_newlineId] = const_cast<StringPool&>(stringPool).InternThreadSafe(inputsNewlineStr.data(), u32(inputsNewlineStr.size()));

							for (u32 i = 0; i < edge.outputs.size(); ++i)
							{
								if (i > 0) outputsStr.push_back(' ');
								CharStringView output = stringPool.GetString(edge.outputs[i]);
								outputsStr.insert(outputsStr.end(), output.data, output.data + output.length);
							}
							if (!outputsStr.empty())
								rspVars[outId] = const_cast<StringPool&>(stringPool).InternThreadSafe(outputsStr.data(), u32(outputsStr.size()));

							CharStringView rspfileStr = stringPool.GetString(rule.rspfile);
							parser.ExpandVariables(rspfileStr.data, rspfileStr.length, rspfilePathBuffer, &rspVars, edge.scopeId);

							CharStringView rspfileContentStr = stringPool.GetString(rule.rspfile_content);
							parser.ExpandVariables(rspfileContentStr.data, rspfileContentStr.length, rspContent, &rspVars, edge.scopeId);

							StringBuffer<> fullRspPath;
							fullRspPath.Append(workingDir);
							fullRspPath.EnsureEndsWithSlash();
							u32 charIdx = 0;
							if (rspfilePathBuffer.size() >= 2 && rspfilePathBuffer[0] == '.' &&
								(rspfilePathBuffer[1] == '/' || rspfilePathBuffer[1] == '\\'))
								charIdx = 2;
							for (; charIdx < rspfilePathBuffer.size(); ++charIdx)
								fullRspPath.Append((tchar)(u8)rspfilePathBuffer[charIdx]);

							rspFullPath = fullRspPath.data;
						}
					}
				}

				// Build description: friendly rule type + concise output path
				CharStringView ruleNameStr = stringPool.GetString(edge.ruleName);

				// Find prefix before '__' (Chromium: CXX_COMPILER__target_name)
				u32 prefixLen = 0;
				while (prefixLen + 1 < ruleNameStr.length &&
				       !(ruleNameStr.data[prefixLen] == '_' && ruleNameStr.data[prefixLen + 1] == '_'))
					++prefixLen;
				if (prefixLen == ruleNameStr.length)
					prefixLen = ruleNameStr.length < 20 ? ruleNameStr.length : 20;

				// Map common rule prefixes to short human-readable labels
				const tchar* label = nullptr;
				auto prefixIs = [&](const char* s, u32 n) {
					return prefixLen == n && memcmp(ruleNameStr.data, s, n) == 0;
				};
				if      (prefixIs("CXX_COMPILER",  12)) label = TC("C++");
				else if (prefixIs("C_COMPILER",    10)) label = TC("C");
				else if (prefixIs("LINK",           4)) label = TC("Link");
				else if (prefixIs("SOLINK_MODULE", 13)) label = TC("Link.so");
				else if (prefixIs("SOLINK",         6)) label = TC("Link.so");
				else if (prefixIs("ALINK",          5)) label = TC("Lib");
				else if (prefixIs("ACTION",         6)) label = TC("Action");
				else if (prefixIs("STAMP",          5)) label = TC("Stamp");
				else if (prefixIs("COPY",           4)) label = TC("Copy");

				TString description;
				if (label)
					description = label;
				else
					for (u32 i = 0; i < prefixLen; ++i)
						description += (tchar)(u8)ruleNameStr.data[i];

				if (!edge.outputs.empty())
				{
					CharStringView out = stringPool.GetString(edge.outputs[0]);

					// Find last two path separators
					const char* lastSep = nullptr;
					const char* prevSep = nullptr;
					for (u32 i = 0; i < out.length; ++i)
						if (out.data[i] == '/' || out.data[i] == '\\')
						{ prevSep = lastSep; lastSep = out.data + i; }

					// Find extension within filename (stop at separator)
					const char* ext = nullptr;
					for (u32 i = out.length; i > 0; --i)
					{
						if (out.data[i - 1] == '.' ) { ext = out.data + i - 1; break; }
						if (out.data[i - 1] == '/' || out.data[i - 1] == '\\') break;
					}

					// Show parent/file.o for object files (many share the same filename)
					bool isObj = ext && (strcmp(ext, ".o") == 0 || strcmp(ext, ".obj") == 0);
					const char* nameStart = (isObj && prevSep) ? prevSep + 1
					                      : lastSep            ? lastSep + 1
					                      :                      out.data;
					u32 nameLen = u32(out.data + out.length - nameStart);

					if (!description.empty())
						description += TC(" ");
					for (u32 i = 0; i < nameLen; ++i)
						description += (tchar)(u8)nameStart[i];
				}

				if (description.size() > 60) { description.resize(57); description += TC("..."); }

				// Rsp file I/O - dirCache is Futex-protected (thread-safe)
				if (!rspFullPath.empty())
				{
					const tchar* lastSep = nullptr;
					for (const tchar* p = rspFullPath.c_str(); *p; ++p)
						if (*p == '/' || *p == '\\') lastSep = p;
					if (lastSep && lastSep > rspFullPath.c_str())
					{
						TString dirPath(rspFullPath.c_str(), u32(lastSep - rspFullPath.c_str()));
						//logger.Info(TC("CREATEDIR: %s"), dirPath.c_str());
						dirCache.CreateDirectory(logger, dirPath.c_str());
					}
					FileHandle rspHandle = CreateFileW(rspFullPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, CREATE_ALWAYS, DefaultAttributes());
					if (rspHandle == InvalidFileHandle)
						logger.Error(TC("Failed to create rsp file %s (%s)"), rspFullPath.c_str(), LastErrorToText().data);
					else
					{
						WriteFile(logger, rspFullPath.c_str(), rspHandle, rspContent.data(), u32(rspContent.size()));
						CloseFile(rspFullPath.c_str(), rspHandle);
					}
				}

				// Create output directories (like ninja does before every edge)
				{
					StringBuffer<512> tmp1, tmp2;
					Vector<char> expandBuf;
					auto createOutputDir = [&](u32 id)
					{
						CharStringView rel = stringPool.GetString(id);
						// Output paths may contain variables (e.g. $builddir); expand before use
						expandBuf.clear();
						parser.ExpandVariables(rel.data, rel.length, expandBuf, nullptr, edge.scopeId);
						tmp1.Clear().Append(expandBuf.data(), u32(expandBuf.size()));
						FixPath(tmp2.Clear(), tmp1, workingDir);
						while (tmp2.count > 0 && tmp2.data[tmp2.count - 1] != PathSeparator)
							--tmp2.count;
						if (tmp2.count > 0)
						{
							tmp2.data[tmp2.count] = 0;
							dirCache.CreateDirectory(logger, tmp2.data);
						}
					};
					for (u32 id : edge.outputs)        createOutputDir(id);
					for (u32 id : edge.implicitOutputs) createOutputDir(id);
				}

				// Dep walk - fresh scratch vectors per work item
				Vector<u8> visitedEdgesFlags;
				Vector<u8> addedProcessesFlags;
				Vector<u32> processDependencies;
				processDependencies.reserve(256);

				auto addDependency = [&](u32 depTargetId, auto& self) -> void
				{
					if (depTargetId >= outputToEdge.size() || outputToEdge[depTargetId] == ~0u)
						return;
					u32 depEdgeIdx = outputToEdge[depTargetId];
					if (!edgesToBuildFlags[depEdgeIdx])
						return;
					if (depEdgeIdx >= visitedEdgesFlags.size())
						visitedEdgesFlags.resize(depEdgeIdx + 1, 0);
					if (visitedEdgesFlags[depEdgeIdx] || depEdgeIdx == edgeIdx)
						return;
					visitedEdgesFlags[depEdgeIdx] = 1;

					const auto& depEdge = edges[depEdgeIdx];
					if (depEdge.ruleName == phonyId)
					{
						for (u32 id : depEdge.inputs) self(id, self);
						for (u32 id : depEdge.implicitDeps) self(id, self);
						for (u32 id : depEdge.orderOnlyDeps) self(id, self);
					}
					else
					{
						u32 depProcessIdx = edgeToProcessIndex[depEdgeIdx];
						if (depProcessIdx != ~0u)
						{
							if (depProcessIdx >= addedProcessesFlags.size())
								addedProcessesFlags.resize(depProcessIdx + 1, 0);
							if (!addedProcessesFlags[depProcessIdx])
							{
								processDependencies.push_back(depProcessIdx);
								addedProcessesFlags[depProcessIdx] = 1;
							}
						}
					}
				};

				for (u32 id : edge.inputs) addDependency(id, addDependency);
				for (u32 id : edge.implicitDeps) addDependency(id, addDependency);
				for (u32 id : edge.orderOnlyDeps) addDependency(id, addDependency);


				struct CacheInfo
				{
					Scheduler* scheduler;
					const StringPool* stringPool;
					StringView workingDir;
					Vector<u32> inputs;
					Vector<u32> outputs;
				};

				StringBuffer<512> fixedExecutable;
				// Non-absolute paths (bare names like "cl", or relative paths like "./tool")
				// must be resolved via SearchPathForFile so UBA's detouring layer receives
				// a real absolute path. FixPath would prepend workingDir unconditionally,
				// turning "cl" into "D:\workdir\cl" which defeats PATH lookup.
				if (!IsAbsolutePath(executable.c_str()))
				{
					if (!scheduler.GetSession().GetSearchPathCache().SearchPathForFile(logger, fixedExecutable, executable, workingDir, {}))
						fixedExecutable.Append(executable.c_str(), u32(executable.length())); // not found; pass through and let the OS report the error
				}
				else
					FixPath(fixedExecutable, executable, workingDir);

				ProcessStartInfo pinfo;
				pinfo.application = fixedExecutable.data;
				pinfo.arguments   = arguments.c_str();
				pinfo.workingDir  = workingDir.data;
				pinfo.description = description.c_str();
				pinfo.trackInputs = true;

				EnqueueProcessInfo epi(pinfo);
				epi.weight             = 1.0f;
				epi.canDetour          = true;
				epi.canExecuteRemotely = true;
				epi.dependencies       = processDependencies.data();
				epi.dependencyCount    = u32(processDependencies.size());
				epi.cacheBucketId      = cacheBucketId;

				Vector<tchar> knownInputsBuffer;
				u32 knownInputsCount = 0;
				{
					knownInputsBuffer.reserve((edge.inputs.size() + edge.implicitDeps.size()) * (workingDir.count + 10));
					StringBuffer<512> tmp1;
					StringBuffer<512> tmp2;
					auto addInput = [&](u32 id)
						{
							auto view = stringPool.GetString(id);
							tmp1.Clear().Append(view.data, view.length);
							FixPath(tmp2.Clear(), tmp1, workingDir);
							u32 oldSize = u32(knownInputsBuffer.size());
							knownInputsBuffer.resize(oldSize + tmp2.count + 1);
							memcpy(knownInputsBuffer.data() + oldSize, tmp2.data, tmp2.count * sizeof(tchar));
							knownInputsBuffer[oldSize + tmp2.count] = 0;
							++knownInputsCount;
						};
					for (u32 id : edge.inputs) addInput(id);
					for (u32 id : edge.implicitDeps) addInput(id);
					if (knownInputsCount)
					{
						knownInputsBuffer.push_back(0); // final empty null terminator
						epi.knownInputs      = knownInputsBuffer.data();
						epi.knownInputsBytes = u32(knownInputsBuffer.size() * sizeof(tchar));
						epi.knownInputsCount = knownInputsCount;
					}
				}

				Vector<tchar> knownOutputsBuffer;
				u32 knownOutputsCount = 0;
				{
					knownOutputsBuffer.reserve((edge.outputs.size() + edge.implicitOutputs.size()) * (workingDir.count + 10));
					StringBuffer<512> tmp1;
					StringBuffer<512> tmp2;
					auto addOutput = [&](u32 id)
					{
						auto view = stringPool.GetString(id);
						tmp1.Clear().Append(view.data, view.length);
						FixPath(tmp2.Clear(), tmp1, workingDir);
						u32 oldSize = u32(knownOutputsBuffer.size());
						knownOutputsBuffer.resize(oldSize + tmp2.count + 1);
						memcpy(knownOutputsBuffer.data() + oldSize, tmp2.data, tmp2.count * sizeof(tchar));
						knownOutputsBuffer[oldSize + tmp2.count] = 0;
						++knownOutputsCount;
					};
					for (u32 id : edge.outputs)
						addOutput(id);
					for (u32 id : edge.implicitOutputs)
						addOutput(id);
					if (knownOutputsCount)
					{
						knownOutputsBuffer.push_back(0); // final empty null terminator
						epi.knownOutputs      = knownOutputsBuffer.data();
						epi.knownOutputsBytes = u32(knownOutputsBuffer.size() * sizeof(tchar));
						epi.knownOutputsCount = knownOutputsCount;
					}
				}

				//if (!forceRemote)
				{
					if (ShouldForceRunLocally(description))
						epi.canExecuteRemotely = false;

					// Linking is slow since there is no application rule to preparse obj files so they will be transferred sequentially
					epi.canExecuteRemotely = epi.canExecuteRemotely
						&& description.compare(0, 6, TC("solin ")) != 0
						&& description.compare(0, 4, TC("lin ")) != 0
						&& description.compare(0, 5, TC("alin ")) != 0;
				}

				scheduler.ResumeQueuedProcess(processIdx, epi);

				if (yamlFile && baseProcessIdx != ~0u)
				{
					u32 slot = processIdx - baseProcessIdx;
					auto& entry = yamlEntries[slot];
					entry.executable         = TString(fixedExecutable.data);
					entry.arguments          = arguments;
					entry.workingDir         = TString(workingDir.data, workingDir.count);
					entry.description        = description;
					entry.weight             = epi.weight;
					entry.canExecuteRemotely = epi.canExecuteRemotely;
					entry.canDetour          = epi.canDetour;
					entry.dependencies       = processDependencies;
				}

				processedCount++;
			}, 1, TC("NinjaResume"));
		}

		// Help drain work items on this thread while waiting
		workManager.DoWork(1000000);
		workManager.FlushWork();

		// Write YAML file if requested (all work items are done so yamlEntries is fully populated)
		if (yamlFile && !yamlEntries.empty())
		{
			Vector<char> buf;
			buf.reserve(4 * 1024 * 1024);

			auto appendStr = [&](const char* s) {
				buf.insert(buf.end(), s, s + strlen(s));
			};
			auto appendTStr = [&](const TString& s) {
				for (tchar c : s) buf.push_back((char)(u8)c);
			};
			auto appendU32 = [&](u32 v) {
				char tmp[16];
				#if PLATFORM_WINDOWS
				_itoa_s(v, tmp, sizeof(tmp), 10);
				#else
				snprintf(tmp, 16, "%d", v);
				#endif
				appendStr(tmp);
			};

			appendStr("processes:\n");

			for (u32 slot = 0; slot < u32(yamlEntries.size()); ++slot)
			{
				const auto& e = yamlEntries[slot];
				if (e.executable.empty())
					continue;
				u32 id = baseProcessIdx + slot;

				appendStr("  - id: "); appendU32(id); appendStr("\n");
				appendStr("    app: "); appendTStr(e.executable); appendStr("\n");
				appendStr("    arg: "); appendTStr(e.arguments);  appendStr("\n");
				appendStr("    dir: "); appendTStr(e.workingDir); appendStr("\n");
				appendStr("    desc: "); appendTStr(e.description); appendStr("\n");

				if (e.weight != 1.0f)
				{
					char tmp[32];
					snprintf(tmp, sizeof(tmp), "    weight: %.2f\n", e.weight);
					appendStr(tmp);
				}
				if (!e.canExecuteRemotely)
					appendStr("    remote: false\n");
				if (!e.canDetour)
					appendStr("    detour: false\n");

				if (!e.dependencies.empty())
				{
					appendStr("    dep: [");
					for (u32 di = 0; di < u32(e.dependencies.size()); ++di)
					{
						if (di > 0) appendStr(", ");
						appendU32(e.dependencies[di]);
					}
					appendStr("]\n");
				}
			}

			FileHandle fh = CreateFileW(yamlFile, GENERIC_WRITE, FILE_SHARE_READ, CREATE_ALWAYS, DefaultAttributes());
			if (fh != InvalidFileHandle)
			{
				WriteFile(logger, yamlFile, fh, buf.data(), u32(buf.size()));
				CloseFile(yamlFile, fh);
				logger.Info(TC("Wrote YAML file: %s (%u entries)"), yamlFile, u32(yamlEntries.size()));
			}
			else
				logger.Error(TC("Failed to create YAML file: %s"), yamlFile);
		}

		u64 totalTime = GetTime() - totalStartTime;
		u64 queueTime = GetTime() - queueStartTime;

		u32 totalBuilt = 0;
		for (u32 i = 0; i < u32(edges.size()); ++i)
			if (edgesToBuildFlags[i]) ++totalBuilt;

		logger.Detail(TC("Enqueued %u commands, skipped %u (of %u needed edges)"), processedCount.load(), skippedCount.load(), totalBuilt);
		logger.Detail(TC("  Queue time: %s"), TimeToText(queueTime).str);
		logger.Detail(TC("  Total time: %s"), TimeToText(totalTime).str);
		return true;
	}

	// Helper to split command line into executable and arguments
	static bool SplitCommand(const TString& fullCommand, TString& outExecutable, TString& outArguments)
	{
		if (fullCommand.empty())
			return false;

		const tchar* p   = fullCommand.c_str();
		const tchar* end = p + fullCommand.length();

		while (p < end && (*p == ' ' || *p == '\t')) ++p;
		if (p >= end) return false;

		const tchar* exeStart = p;
		const tchar* exeEnd   = nullptr;

		if (*p == '"')
		{
			++p;
			exeStart = p;
			while (p < end && *p != '"') ++p;
			exeEnd = p;
			if (p < end) ++p;
		}
		else
		{
			while (p < end && *p != ' ' && *p != '\t') ++p;
			exeEnd = p;
		}

		outExecutable = TString(exeStart, u32(exeEnd - exeStart));

		while (p < end && (*p == ' ' || *p == '\t')) ++p;
		outArguments = (p < end) ? TString(p, u32(end - p)) : TC("");

		return true;
	}
}
