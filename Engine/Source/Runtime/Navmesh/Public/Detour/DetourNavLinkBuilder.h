// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreTypes.h"
#include "DetourAlloc.h"
#include "Detour/DetourLargeWorldCoordinates.h"
#include "Detour/DetourNavLinkBuilderConfig.h"

//@UE BEGIN

struct dtLinkBuilderConfig
{
	TArray<dtNavLinkBuilderJumpConfig> jumpConfigs;
	
	dtReal agentRadius = 0;
	dtReal agentHeight = 0;
	dtReal agentClimb = 0;
	dtReal cellSize = 0;
	dtReal cellHeight = 0;
};

struct rcHeightfield;
struct rcCompactHeightfield;

struct dtLinkBuilderData
{
	bool generatingLinks = false;
};

class rcContext;
struct rcConfig;

class dtNavLinkBuilder
{
	dtLinkBuilderConfig m_linkBuilderConfig;

	dtReal m_cs = 0;
	dtReal m_csSquared = 0;
	dtReal m_ch = 0;
	dtReal m_invCs = 0;
	const rcHeightfield* m_solid = nullptr;
	const rcHeightfield* m_modifiersHF = nullptr;
	const rcCompactHeightfield* m_chf = nullptr;

	struct Edge
	{
		dtReal sp[3], sq[3];
	};
	TArray<Edge, TInlineAllocator<32>> m_edges;
	
public:	
	static constexpr int MAX_SPINE = 8;
	int getEdgeCount() const { return m_edges.Num(); }
	
	struct TrajectorySample
	{
		// Min and max heights relative to the height on the segment between the start and the end point (at the sampling locations). 
		float ymin = 0.f;
		float ymax = 0.f;
		
		bool floorStart = false;
		bool floorEnd = false;
	};
	
	struct Trajectory2D
	{
		float spine[2*MAX_SPINE];		// [x,y] relative points representing the desired trajectory (one spine with MAX_SPINE points)
		float radiusOverflow = 0.f;		// extra distance at the start and end of the spine to lookup for samples

		TArray<TrajectorySample, TInlineAllocator<8>> samples;	// samples along trajectory slices to check for collision
		
		unsigned char nspine = 0;		// @todo: remove (use direclty MAX_SPINE) or make relative to trajectory type and config
	};

private:	
	enum GroundSampleFlag : unsigned char
	{
		UNSET = 0,
		HAS_GROUND = 1,
		UNRESTRICTED = 4,
	};
	
	struct GroundSample
	{
		dtReal height;
		GroundSampleFlag flags;
	};

	struct PotentialSeg
	{
		unsigned char mark;
		int idx;
		float umin, umax;
		float dmin, dmax;
		float sp[3], sq[3];
	};
	
	struct GroundSegment
	{
		GroundSegment() : ngsamples(0) {}
		NAVMESH_API ~GroundSegment();

		dtReal p[3], q[3];
		TArray<GroundSample, TInlineAllocator<16>> gsamples;
		unsigned short ngsamples;
		unsigned short npass;
	};
	
public:
	static constexpr uint8 INVALID_CONFIG_INDEX = 0xFF;
	
	struct EdgeSampler
	{
		Trajectory2D trajectory;
	
		GroundSegment start;
		GroundSegment end;

		dtReal rigp[3], rigq[3];		// edge
		dtReal ax[3], ay[3], az[3];		// axis along edge

		float groundRange;
		uint8 configIndex = INVALID_CONFIG_INDEX;
	};

	enum JumpLinkFlag : unsigned char
	{
		FILTERED = 0,
		VALID = 1,
	};
	
	struct JumpLink
	{
		dtReal spine0[MAX_SPINE*3];
		dtReal spine1[MAX_SPINE*3];
		int nspine = 0;
		JumpLinkFlag flags = VALID;
		uint8 configIndex = INVALID_CONFIG_INDEX;
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)		
		short debugSourceEdge = -1;
#endif
	};
	TArray<JumpLink, TInlineAllocator<16>> m_links;

private:
	int m_debugSelectedEdge = -1;

	friend NAVMESH_API void duDebugDrawNavLinkBuilder(struct duDebugDraw* dd, const dtNavLinkBuilder& linkBuilder, unsigned int drawFlags, const EdgeSampler* es);
	
	friend NAVMESH_API void duDebugDrawTrajectorySamples(struct duDebugDraw* dd, const dtNavLinkBuilder& linkBuilder, const dtReal* pa, const dtReal* pb,
														 const dtNavLinkBuilder::Trajectory2D* trajectory, const dtReal* trajectoryDir);

	friend NAVMESH_API void duDrawGroundSegment(struct duDebugDraw* dd, const dtNavLinkBuilder::GroundSegment& segment);
	
public:
	// Loops through contours to store edge points in world coordinates.
	NAVMESH_API bool findEdges(rcContext& ctx, const rcConfig& cfg, const dtLinkBuilderConfig& builderConfig,
							   const struct dtTileCacheContourSet& lcset, const dtReal* orig,
							   const rcHeightfield* solidHF, const rcCompactHeightfield* compactHF);
	NAVMESH_API bool findEdges(rcContext& ctx, const rcConfig& cfg, const dtLinkBuilderConfig& builderConfig,
							   const struct dtTileCacheContourSet& lcset, const dtReal* orig,
							   const rcHeightfield* solidHF, const rcHeightfield* modifiersHF, const rcCompactHeightfield* compactHF);

	// For all edges, sample edges (sampleEdgeForLinks) and add links to m_links
	NAVMESH_API void buildForAllEdges(rcContext& ctx, const dtLinkBuilderConfig& acfg, const dtNavLinkBuilderJumpConfig& jumpConfig);

	NAVMESH_API void debugBuildEdge(const dtLinkBuilderConfig& acfg, int edgeIndex, EdgeSampler& sampler, const dtNavLinkBuilderJumpConfig& jumpConfig);

	// Prepares isLinkTrajectoryBlocked to test generated links against modifiersHF, without building edges.
	NAVMESH_API void initLinkTrajectoryChecks(const dtLinkBuilderConfig& builderConfig, const rcHeightfield* modifiersHF);

	// Returns true if the trajectory of a link generated with jumpConfig, from startPos to endPos (ground positions), collides with the heightfield given to initLinkTrajectoryChecks.
	NAVMESH_API bool isLinkTrajectoryBlocked(const dtNavLinkBuilderJumpConfig& jumpConfig, const dtReal* startPos, const dtReal* endPos) const;

private:
	void initTrajectorySamples(const float groundRange, Trajectory2D* trajectory) const;
	bool isTrajectoryClear(const dtReal* pa, const dtReal* pb, const Trajectory2D* trajectory, const dtReal* trajectoryDir) const;
	
	void initJumpRig(EdgeSampler* es, const dtReal* sp, const dtReal* sq,
						 const dtNavLinkBuilderJumpConfig& config) const;

	// Sets up the jump rig, the trajectory samples and the start and end segments of an edge, without sampling ground (used by isLinkTrajectoryBlocked).
	void initEdgeSampler(EdgeSampler* es, const dtReal* sp, const dtReal* sq, const dtNavLinkBuilderJumpConfig& jumpConfig) const;

	// Horizontal distance around a ground sample within which getCompactHeightfieldHeight looks for ground. mayHaveGround relies on it.
	dtReal groundSearchRadius() const
	{
		return m_cs;
	}

	bool getCompactHeightfieldHeight(const dtReal* pt, const dtReal hrange, dtReal* height) const;

	// Returns false when no sample of the segment can find ground in getCompactHeightfieldHeight, so that sampling it would set no HAS_GROUND.
	// Returns true when ground may be there, or when the cells around the segment are more than sampling would read.
	bool mayHaveGround(const GroundSegment& seg, const int nsamples, const dtReal groundRange) const;

	bool checkHeightfieldCollision(const rcHeightfield* hf, const dtReal x, const dtReal ymin, const dtReal ymax, const dtReal z) const;

	void sampleGroundSegment(GroundSegment* seg, const int nsamples, const float groundRange) const;

	// Update the min height of the trajectory samples from the height of the ground at the start and the end of the trajectories.
	// This method must be called after the segments have been sampled for ground. 
	void updateTrajectorySamples(EdgeSampler* es) const;
	
	void sampleAction(EdgeSampler* es) const;
	
	void filterOverlappingLinks(const float edgeDistanceThreshold);

	// Samples an edge with no early exit, so that the debug draw of debugBuildEdge has the whole sampler.
	bool debugSampleEdge(const dtNavLinkBuilderJumpConfig& jumpConfig, const dtReal* sp, const dtReal* sq, EdgeSampler* sampler) const;

	// Sets the start and end ground segments of a sampler from its rig and spine. Returns the number of ground samples per segment.
	int initGroundSegments(const dtNavLinkBuilderJumpConfig& jumpConfig, EdgeSampler* es) const;

	// Samples an edge for buildForAllEdges, like debugSampleEdge. Returns false, with the sampler partly filled, when the edge can start no link.
	bool sampleEdgeForLinks(const dtNavLinkBuilderJumpConfig& jumpConfig, const dtReal* sp, const dtReal* sq, EdgeSampler* es) const;

	void addEdgeLinks(const dtLinkBuilderConfig& builderConfig, const EdgeSampler* es, const int edgeIndex);
};
//@UE END
