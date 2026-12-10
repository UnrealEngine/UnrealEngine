// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// JSON sidecar cache for the autorig-ingested PCA parameter map. Lives next to the DNA
// file as @c <dna_path>.pca_cache.json (or any other path the caller passes in). The
// cache is opt-in: if the caller doesn't supply a path, ingestion runs as today.
//
// Design context: see §17.9 "Plan of record: geometric-fit ingestion + JSON sidecar cache"
// in autorigging_docs/notes/design-rig-calibration-corrective.md. The geometric ingestion
// (RegisterPoseGeometric) takes ~10 s/expression × 412 expressions ≈ 70 min on the rw002
// rig, which would be re-paid by every scenario in a 52-scenario sweep without caching.
// The sidecar lets the second-and-later runs read the result instead of recomputing.
//
// Cache validity is checked by a signature object containing:
//   - database_version_identifier  : from RigCalibrationDatabaseDescription's `version_identifier`
//     JSON field. Bumped by the database author when the model corpus changes.
//   - dna_content_hash             : FNV-1a 64-bit hex of the DNA bytes. Detects actor switches.
//   - ingestion_fit_method         : "RegisterPoseGeometric" or "ProjectPoseDelta" — different
//     methods produce different params for the same target, so they must invalidate each other.
//   - ingestion_fit_revision       : an integer bumped whenever the fitting algorithm changes
//     in a way that would invalidate previously-cached params. Defined as @c kIngestionFitRevision
//     below. Bump it when you change the GN iteration count, regularization formula, mask logic,
//     etc.
//   - ingestion_regularization     : the @c lambda value used. Different lambdas yield different
//     fits, so they invalidate each other.
//
// On a signature mismatch any subset of fields can differ; every mismatched field emits a
// LOG_WARNING with the [PCA-CACHE MISS] prefix so the operator can see exactly why we are
// refitting. We then proceed with a fresh fit and overwrite the cache.

#pragma once

#include <rigcalibration/RigCalibration.h>

#include <Eigen/Dense>

#include <map>
#include <string>

namespace trio { class BoundedIOStream; }

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

struct IngestionCacheSignature
{
    std::string database_version_identifier;
    std::string dna_content_hash;
    std::string ingestion_fit_method;       //!< "RegisterPoseGeometric" | "ProjectPoseDelta"
    int         ingestion_fit_revision = 0; //!< Bump when algorithm changes. See kIngestionFitRevision.
    float       ingestion_regularization = 0.0f;
};

namespace IngestionCache
{
    //! Schema version for the on-disk JSON. Bump when the file format changes in a way old
    //! readers can't handle. Backward-compatible additions don't need a bump.
    constexpr int kSchemaVersion = 1;

    //! Revision of the ingestion fit algorithm. Bump alongside any code change that
    //! invalidates previously-cached params (different GN iteration count, different
    //! regularization formula, different mask logic, etc.). Embedded in the cache
    //! signature so old cache files are correctly rejected.
    constexpr int kIngestionFitRevision = 1;

    //! Default cache path for a DNA file. Returns empty string if @p dnaPath is empty.
    //!
    //! When @p versionIdentifier is non-empty the path is
    //!   "<dnaPath>.<versionIdentifier>.pca_cache.json"
    //! so that caches for different databases (e.g. the non-corrective and corrective DBs,
    //! which carry different `version_identifier` fields) coexist on disk for the same DNA
    //! instead of clobbering each other on every DB switch. When @p versionIdentifier is
    //! empty the legacy unversioned name "<dnaPath>.pca_cache.json" is produced (kept only
    //! as a fallback; production callers should always pass the DB version identifier).
    std::string DefaultCachePathForDna(const std::string& dnaPath,
                                       const std::string& versionIdentifier = std::string());

    //! Convert RigCalibration::IngestionFitMethod to a canonical short string.
    std::string FitMethodToString(RigCalibration::IngestionFitMethod method);

    //! FNV-1a 64-bit hash of a byte buffer, formatted as 16-char zero-padded hex.
    //! Non-cryptographic but >> sufficient for accidental-collision detection on a single
    //! actor's DNA file vs another.
    std::string Fnv1a64Hex(const void* data, std::size_t size);

    //! Compute Fnv1a64Hex over the entire contents of a trio BoundedIOStream by seeking
    //! to position 0 and reading @c size() bytes. Restores the seek position afterwards
    //! so concurrent users of the stream don't see a side-effect.
    std::string HashTrioBoundedStream(trio::BoundedIOStream* stream);

    //! Compute Fnv1a64Hex over the contents of a file on disk. Returns empty string on
    //! read error (a non-empty file produces a 16-char hex string, so an empty return is
    //! distinguishable). Use for actor-DNA fingerprinting from wrappers that don't keep
    //! the loaded DNA byte stream around (e.g. RigCalibrationWrapperMetahuman, which
    //! consumes the stream during construction of @c dna::BinaryStreamReader and discards
    //! the byte-level access afterwards).
    std::string HashFile(const std::string& path);

    //! Construct a signature with the given fields. Convenience.
    IngestionCacheSignature BuildSignature(
        const std::string& databaseVersionIdentifier,
        const std::string& dnaContentHash,
        RigCalibration::IngestionFitMethod method,
        float regularization);

    //! Compare cached vs current signatures. Returns true iff every field matches. On any
    //! mismatch logs a @c LOG_WARNING with prefix @c "[PCA-CACHE MISS]" for each mismatched
    //! field so the operator sees the full reason set, not just the first.
    bool SignaturesMatch(const IngestionCacheSignature& cached,
                         const IngestionCacheSignature& current);

    //! Load a cache file from @p path. Populates @p outSig and @p outExprStates on success.
    //! Returns false if the file is missing, unreadable, malformed, or its schema version
    //! is newer than @c kSchemaVersion. Logs the specific failure mode at warning level.
    //! Does NOT compare against the current signature — that's the caller's job via
    //! @c SignaturesMatch().
    bool LoadCacheFromFile(
        const std::string& path,
        IngestionCacheSignature& outSig,
        std::map<std::string, Eigen::VectorXf>& outExprStates);

    //! Save a cache file to @p path. Writes via tmp + atomic-rename so a crash mid-write
    //! can't leave a half-written cache around. Returns false on filesystem errors.
    //! @p ingestionWalltimeMs is recorded in the cache's metadata block for diagnostics
    //! (compare to the cache-hit cold-path savings).
    bool SaveCacheToFile(
        const std::string& path,
        const IngestionCacheSignature& sig,
        const std::map<std::string, Eigen::VectorXf>& exprStates,
        double ingestionWalltimeMs);
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
