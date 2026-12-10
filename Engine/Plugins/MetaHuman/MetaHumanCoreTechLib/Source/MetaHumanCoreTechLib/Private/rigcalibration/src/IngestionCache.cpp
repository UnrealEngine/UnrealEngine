// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if defined(TITAN_WITH_AUTORIGGING) && TITAN_WITH_AUTORIGGING

#include <rigcalibration/IngestionCache.h>

#include <carbon/common/Log.h>
#include <carbon/io/JsonIO.h>

#include <trio/Stream.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

namespace IngestionCache
{

std::string DefaultCachePathForDna(const std::string& dnaPath, const std::string& versionIdentifier)
{
    if (dnaPath.empty()) { return std::string(); }
    if (versionIdentifier.empty()) { return dnaPath + ".pca_cache.json"; }
    return dnaPath + "." + versionIdentifier + ".pca_cache.json";
}

std::string FitMethodToString(RigCalibration::IngestionFitMethod method)
{
    switch (method)
    {
        case RigCalibration::IngestionFitMethod::RegisterPoseGeometric: return "RegisterPoseGeometric";
        case RigCalibration::IngestionFitMethod::ProjectPoseDelta:      return "ProjectPoseDelta";
        case RigCalibration::IngestionFitMethod::AutorigParameters:     return "AutorigParameters";
    }
    return "Unknown";
}

std::string Fnv1a64Hex(const void* data, std::size_t size)
{
    // FNV-1a 64-bit: offset basis = 14695981039346656037ull, prime = 1099511628211ull.
    // Non-cryptographic but ~64 bits of avalanche, more than enough to distinguish
    // distinct actor DNAs in this codebase.
    constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ull;
    constexpr std::uint64_t kFnvPrime       = 1099511628211ull;

    std::uint64_t h = kFnvOffsetBasis;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i)
    {
        h ^= static_cast<std::uint64_t>(bytes[i]);
        h *= kFnvPrime;
    }

    // Zero-padded 16-char hex.
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
}

std::string HashTrioBoundedStream(trio::BoundedIOStream* stream)
{
    if (!stream)
    {
        LOG_WARNING("[PCA-CACHE] HashTrioBoundedStream: null stream");
        return "0000000000000000";
    }

    // Read the entire stream. Save/restore the original seek position to avoid breaking
    // any concurrent reader that has a cached read pointer.
    const std::uint64_t savedPos  = stream->tell();
    const std::uint64_t totalSize = stream->size();

    stream->seek(0);
    std::vector<char> buf(static_cast<std::size_t>(totalSize));
    if (totalSize > 0)
    {
        const std::size_t got = bytesOf(stream->read(buf.data(), static_cast<std::size_t>(totalSize)));
        if (got != static_cast<std::size_t>(totalSize))
        {
            LOG_WARNING("[PCA-CACHE] HashTrioBoundedStream: short read ({} of {} bytes)",
                        (int)got, (int)totalSize);
        }
    }
    stream->seek(savedPos);

    return Fnv1a64Hex(buf.data(), buf.size());
}

std::string HashFile(const std::string& path)
{
    namespace fs = std::filesystem;
    if (path.empty())
    {
        LOG_WARNING("[PCA-CACHE] HashFile: empty path");
        return std::string();
    }
    if (!fs::exists(path))
    {
        LOG_WARNING("[PCA-CACHE] HashFile: path '{}' does not exist", path);
        return std::string();
    }

    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        LOG_WARNING("[PCA-CACHE] HashFile: failed to open '{}' for reading", path);
        return std::string();
    }

    // Stream-read in chunks to avoid loading huge DNA files (~50 MB) into a single
    // contiguous buffer for hashing. FNV-1a is incremental over bytes, so chunked
    // processing produces an identical result to single-buffer.
    constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ull;
    constexpr std::uint64_t kFnvPrime       = 1099511628211ull;
    std::uint64_t h = kFnvOffsetBasis;

    constexpr std::size_t kChunkSize = 1 << 16;
    std::vector<char> buf(kChunkSize);
    while (in)
    {
        in.read(buf.data(), static_cast<std::streamsize>(kChunkSize));
        const std::streamsize got = in.gcount();
        if (got <= 0) { break; }
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(buf.data());
        for (std::streamsize i = 0; i < got; ++i)
        {
            h ^= static_cast<std::uint64_t>(bytes[i]);
            h *= kFnvPrime;
        }
    }

    char hexBuf[17];
    std::snprintf(hexBuf, sizeof(hexBuf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(hexBuf);
}

IngestionCacheSignature BuildSignature(
    const std::string& databaseVersionIdentifier,
    const std::string& dnaContentHash,
    RigCalibration::IngestionFitMethod method,
    float regularization)
{
    IngestionCacheSignature s;
    s.database_version_identifier = databaseVersionIdentifier;
    s.dna_content_hash            = dnaContentHash;
    s.ingestion_fit_method        = FitMethodToString(method);
    s.ingestion_fit_revision      = kIngestionFitRevision;
    s.ingestion_regularization    = regularization;
    return s;
}

namespace
{
    // Compare two floats for "cache-key equality". We require exact bit-equality on the
    // regularization value — different lambda values produce different fits, and even a
    // 1e-7 drift would mean the cached params are wrong for the user's intent.
    bool FloatExactlyEqual(float a, float b)
    {
        return a == b;
    }
} // anonymous namespace

bool SignaturesMatch(const IngestionCacheSignature& cached,
                     const IngestionCacheSignature& current)
{
    bool ok = true;
    auto report = [&](const char* field, const std::string& cv, const std::string& cur) {
        LOG_WARNING("[PCA-CACHE MISS] field={} cached={} current={}", field, cv, cur);
        ok = false;
    };

    // --- Autorig-authored parameters: a relaxed rule, keyed on what the FILE declares ---
    //
    // DEMO SCOPE (2026-08-12). A file written by the autorigging pipeline carries the identity it
    // used to generate the DNA. Three of the five fields cannot meaningfully be compared against a
    // fit-derived `current`:
    //
    //   * ingestion_fit_method / _revision / _regularization describe a fit. No fit happened, so
    //     there is nothing to agree with. Comparing them would reject every such file.
    //   * dna_content_hash is skipped deliberately, not because it is meaningless but because the
    //     three ingestion entry points already hash DIFFERENT BYTES today: RigState hashes a
    //     re-serialization of the DNA (HashTrioBoundedStream over its own memory stream) while both
    //     wrappers hash the file (HashFile). Making an autorig-written hash agree with all three
    //     would mean reconciling that first. The hash IS still written by the producer, as a
    //     diagnostic breadcrumb answering "which DNA was this written beside" after the fact.
    //
    // So the database version identifier is the only thing verified, and acceptance is
    // unconditional — there is no read-source setting gating it. What that buys is one fewer knob
    // to misconfigure; what it costs is the guarantee that a stray autorig file cannot be picked up
    // by surprise. The compensating guard is the shape validation in
    // IngestExpressionStatesFromDnaWithCache (key set + per-model dimensions), which for this
    // source fails loudly rather than falling back to a refit.
    //
    // Keying this on the cached file's own declared method rather than on a caller flag is what
    // makes it apply identically to RigState and to both wrappers: all three go through
    // IngestExpressionStatesFromDnaWithCache, and none of them needs to know about it.
    //
    // FOR PRODUCTION this should become the explicit source selection with authorized fallback
    // described in chapter 9 of autorigging_docs/notes/design-pca-parameter-provenance.md; the
    // demo-scoped decisions and their production intent are tabulated in chapter 15.
    const std::string kAutorigSource =
        FitMethodToString(RigCalibration::IngestionFitMethod::AutorigParameters);
    if (cached.ingestion_fit_method == kAutorigSource)
    {
        if (cached.database_version_identifier != current.database_version_identifier)
        {
            report("database_version_identifier",
                   cached.database_version_identifier,
                   current.database_version_identifier);
            return false;
        }
        LOG_WARNING("[PCA-CACHE RELAXED] source={} dbVersion={} matched. NOT VERIFIED: "
                    "dna_content_hash (file says '{}', this run computed '{}'), "
                    "ingestion_fit_method, ingestion_fit_revision, ingestion_regularization. "
                    "Accepted unconditionally — demo scope, see design-pca-parameter-provenance.md 13.4.",
                    kAutorigSource,
                    cached.database_version_identifier,
                    cached.dna_content_hash,
                    current.dna_content_hash);
        return true;
    }

    if (cached.database_version_identifier != current.database_version_identifier)
    {
        report("database_version_identifier",
               cached.database_version_identifier,
               current.database_version_identifier);
    }
    if (cached.dna_content_hash != current.dna_content_hash)
    {
        report("dna_content_hash",
               cached.dna_content_hash,
               current.dna_content_hash);
    }
    if (cached.ingestion_fit_method != current.ingestion_fit_method)
    {
        report("ingestion_fit_method",
               cached.ingestion_fit_method,
               current.ingestion_fit_method);
    }
    if (cached.ingestion_fit_revision != current.ingestion_fit_revision)
    {
        report("ingestion_fit_revision",
               std::to_string(cached.ingestion_fit_revision),
               std::to_string(current.ingestion_fit_revision));
    }
    if (!FloatExactlyEqual(cached.ingestion_regularization, current.ingestion_regularization))
    {
        report("ingestion_regularization",
               std::to_string(cached.ingestion_regularization),
               std::to_string(current.ingestion_regularization));
    }
    return ok;
}

namespace
{
    // ISO-8601-ish UTC timestamp for the metadata block.
    std::string NowUtcIso8601()
    {
        const auto now   = std::chrono::system_clock::now();
        const auto tt    = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
#if defined(_MSC_VER)
        gmtime_s(&tm, &tt);
#else
        gmtime_r(&tt, &tm);
#endif
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
        return std::string(buf);
    }
} // anonymous namespace

bool LoadCacheFromFile(
    const std::string& path,
    IngestionCacheSignature& outSig,
    std::map<std::string, Eigen::VectorXf>& outExprStates)
{
    namespace fs = std::filesystem;
    if (path.empty() || !fs::exists(path))
    {
        // Quiet absence — most first-runs hit this; not a warning.
        return false;
    }

    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        LOG_WARNING("[PCA-CACHE] cannot open '{}'", path);
        return false;
    }
    std::stringstream ss;
    ss << stream.rdbuf();
    const std::string text = ss.str();

    JsonElement json;
    try
    {
        json = ReadJson(text);
    }
    catch (const std::exception& e)
    {
        LOG_WARNING("[PCA-CACHE] '{}' failed to parse as JSON: {} — refitting", path, e.what());
        return false;
    }

    if (!json.IsObject())
    {
        LOG_WARNING("[PCA-CACHE] '{}' top-level is not an object — refitting", path);
        return false;
    }

    if (!json.Contains("schema_version") || !json["schema_version"].IsInt())
    {
        LOG_WARNING("[PCA-CACHE] '{}' missing/invalid schema_version — refitting", path);
        return false;
    }
    const int schemaVersion = static_cast<int>(json["schema_version"].Get<int64_t>());
    if (schemaVersion > kSchemaVersion)
    {
        LOG_WARNING("[PCA-CACHE] '{}' has schema_version={} but this build supports up to {} — refitting",
                    path, schemaVersion, kSchemaVersion);
        return false;
    }

    if (!json.Contains("signature") || !json["signature"].IsObject())
    {
        LOG_WARNING("[PCA-CACHE] '{}' missing/invalid signature — refitting", path);
        return false;
    }
    const auto& sig = json["signature"];

    auto strField = [&](const char* name) -> std::string {
        if (!sig.Contains(name) || !sig[name].IsString()) { return std::string(); }
        return sig[name].String();
    };
    auto intField = [&](const char* name, int fallback) -> int {
        if (!sig.Contains(name) || !sig[name].IsInt()) { return fallback; }
        return static_cast<int>(sig[name].Get<int64_t>());
    };
    auto fltField = [&](const char* name, float fallback) -> float {
        if (!sig.Contains(name)) { return fallback; }
        if (sig[name].IsDouble()) { return static_cast<float>(sig[name].Get<double>()); }
        if (sig[name].IsInt())    { return static_cast<float>(sig[name].Get<int64_t>()); }
        return fallback;
    };

    outSig.database_version_identifier = strField("database_version_identifier");
    outSig.dna_content_hash            = strField("dna_content_hash");
    outSig.ingestion_fit_method        = strField("ingestion_fit_method");
    outSig.ingestion_fit_revision      = intField("ingestion_fit_revision", -1);
    outSig.ingestion_regularization    = fltField("ingestion_regularization", -1.0f);

    if (!json.Contains("expressions") || !json["expressions"].IsObject())
    {
        LOG_WARNING("[PCA-CACHE] '{}' missing/invalid 'expressions' object — refitting", path);
        return false;
    }
    const auto& exprObj = json["expressions"];

    outExprStates.clear();
    for (const auto& [name, elem] : exprObj.Map())
    {
        if (!elem.IsArray())
        {
            LOG_WARNING("[PCA-CACHE] '{}' expression '{}' is not an array — refitting", path, name);
            return false;
        }
        const auto& arr = elem.Array();
        Eigen::VectorXf vec(static_cast<int>(arr.size()));
        for (int i = 0; i < static_cast<int>(arr.size()); ++i)
        {
            if (arr[i].IsDouble())   { vec(i) = static_cast<float>(arr[i].Get<double>()); }
            else if (arr[i].IsInt()) { vec(i) = static_cast<float>(arr[i].Get<int64_t>()); }
            else
            {
                LOG_WARNING("[PCA-CACHE] '{}' expression '{}' index {} is not numeric — refitting",
                            path, name, i);
                return false;
            }
        }
        outExprStates.emplace(name, std::move(vec));
    }

    return true;
}

bool SaveCacheToFile(
    const std::string& path,
    const IngestionCacheSignature& sig,
    const std::map<std::string, Eigen::VectorXf>& exprStates,
    double ingestionWalltimeMs)
{
    namespace fs = std::filesystem;
    if (path.empty())
    {
        LOG_WARNING("[PCA-CACHE] SaveCacheToFile: empty path");
        return false;
    }

    // NOTE: TITAN_NAMESPACE::JsonElement::operator[] does NOT auto-insert missing keys (it
    // throws CARBON_CRITICAL). Use Insert(key, value) to build up an object from scratch.
    JsonElement root(JsonElement::JsonType::Object);
    root.Insert("schema_version", JsonElement(static_cast<int64_t>(kSchemaVersion)));

    JsonElement sigJ(JsonElement::JsonType::Object);
    sigJ.Insert("database_version_identifier", JsonElement(sig.database_version_identifier));
    sigJ.Insert("dna_content_hash",            JsonElement(sig.dna_content_hash));
    sigJ.Insert("ingestion_fit_method",        JsonElement(sig.ingestion_fit_method));
    sigJ.Insert("ingestion_fit_revision",      JsonElement(static_cast<int64_t>(sig.ingestion_fit_revision)));
    sigJ.Insert("ingestion_regularization",    JsonElement(static_cast<double>(sig.ingestion_regularization)));
    root.Insert("signature", std::move(sigJ));

    JsonElement exprJ(JsonElement::JsonType::Object);
    for (const auto& [name, vec] : exprStates)
    {
        JsonElement arr(JsonElement::JsonType::Array);
        for (int i = 0; i < (int)vec.size(); ++i)
        {
            arr.Append(JsonElement(static_cast<double>(vec(i))));
        }
        exprJ.Insert(name, std::move(arr));
    }
    root.Insert("expressions", std::move(exprJ));

    JsonElement metaJ(JsonElement::JsonType::Object);
    metaJ.Insert("wrote_at_utc",          JsonElement(NowUtcIso8601()));
    metaJ.Insert("ingestion_walltime_ms", JsonElement(ingestionWalltimeMs));
    metaJ.Insert("num_expressions",       JsonElement(static_cast<int64_t>(exprStates.size())));
    root.Insert("metadata", std::move(metaJ));

    // Atomic write: write to tmp then rename. Avoids leaving a half-written cache on
    // crash. The tmp path lives next to the destination so the rename is a same-volume
    // operation (most filesystems guarantee atomicity in that case).
    const std::string tmpPath = path + ".tmp";
    try
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out)
        {
            LOG_WARNING("[PCA-CACHE] failed to open '{}' for write", tmpPath);
            return false;
        }
        // Pretty-print so a human inspecting the cache can read it. The trade-off (larger
        // file, slower parse) is fine for a once-per-DNA artifact.
        WriteJson(out, root, /*tabs=*/2);
        out.close();

        std::error_code ec;
        fs::rename(tmpPath, path, ec);
        if (ec)
        {
            // Some filesystems require the destination not to exist for rename. Remove and retry.
            fs::remove(path, ec);
            fs::rename(tmpPath, path, ec);
            if (ec)
            {
                LOG_WARNING("[PCA-CACHE] rename '{}' -> '{}' failed: {}", tmpPath, path, ec.message());
                return false;
            }
        }
    }
    catch (const std::exception& e)
    {
        LOG_WARNING("[PCA-CACHE] SaveCacheToFile threw: {}", e.what());
        return false;
    }

    return true;
}

} // namespace IngestionCache

CARBON_NAMESPACE_END(TITAN_NAMESPACE)

#endif // TITAN_WITH_AUTORIGGING
