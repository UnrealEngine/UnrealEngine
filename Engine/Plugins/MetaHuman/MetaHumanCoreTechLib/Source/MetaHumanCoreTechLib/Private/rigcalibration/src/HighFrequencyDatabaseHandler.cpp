// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if defined(TITAN_WITH_AUTORIGGING) && TITAN_WITH_AUTORIGGING

#include <rigcalibration/HighFrequencyDatabaseHandler.h>
#include <trio/Stream.h>
#include <dna/BinaryStreamReader.h>
#include <carbon/utils/TaskThreadPoolUtils.h>
#include <resourceloader/MetaHumanFileResourceLoader.h>


#include <filesystem>
#include <mutex>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

struct HighFrequencyDatabaseHandler::Private
{
    // without preloading, the streams and readers are opened when a DNA is requested (GetDnaReader is const)
    mutable std::vector<FMetaHumanFileResourceLoader::BoundedStreamPtr> filestreams;
    mutable std::vector<dna::BinaryStreamReader*> readers;
    std::vector<std::string> paths;
    //! why a reader is null, when it is known
    mutable std::vector<std::string> errors;
    // Initialised, so that the guards in GetDnaReader hold even if Init was never called: an
    // uninitialised dnaCount would let an out-of-range index through on a garbage comparison.
    bool preloaded = false;
    int dnaCount = 0;
    bool withBlendshapes = true;
    dna::DataLayer layersToLoad = dna::DataLayer::All;
    //! without preloading, a DNA is opened and read when it is first requested; the mutex lets requests run concurrently.
    //! A reader is read once, so one that GetDnaReader returned stays valid and unchanged until the next Init or the
    //! destruction of the handler. Init must not run concurrently with requests.
    mutable std::mutex requestMutex;

    //! opens the stream and reader of DNA @p i; on failure the reader stays null and the error is kept
    void Open(int i) const
    {
        try
        {
            filestreams[i] = FMetaHumanFileResourceLoader::GetBoundedIOStreamFromFile(paths[i]);
        }
        catch (const std::exception& e)
        {
            errors[i] = e.what();
        }
        if (filestreams[i])
        {
            readers[i] = dna::BinaryStreamReader::create(filestreams[i].get(), layersToLoad);
        }
    }

    //! reads DNA @p i, opened by Open, and closes its stream (from a host resource loader, a memory copy of the whole
    //! file): the reader keeps what it read. On failure, a status or an exception, the reader is destroyed and the error
    //! is kept, so a partly read DNA is never returned. Reads on different DNAs may run concurrently, as the status is
    //! per thread.
    void Read(int i) const
    {
        bool bRead = false;
        try
        {
            readers[i]->read();
            bRead = dna::Status::isOk();
            if (!bRead)
            {
                errors[i] = dna::Status::get().message;
            }
        }
        catch (const std::exception& e)
        {
            errors[i] = e.what();
        }
        if (!bRead)
        {
            dna::BinaryStreamReader::destroy(readers[i]);
            readers[i] = nullptr;
        }
        filestreams[i].reset();
    }

    //! closes the DNAs of a previous Init, so that none of them is returned for the new database
    void Reset();
};

HighFrequencyDatabaseHandler::HighFrequencyDatabaseHandler()
    : m(new Private)
{}

HighFrequencyDatabaseHandler::~HighFrequencyDatabaseHandler()
{
    m->Reset();
}

void HighFrequencyDatabaseHandler::Private::Reset()
{
    // the readers use the streams
    for (auto reader : readers)
    {
        if (reader)
        {
            dna::BinaryStreamReader::destroy(reader);
        }
    }
    readers.clear();
    filestreams.clear();
    paths.clear();
    errors.clear();
    dnaCount = 0;
}

void HighFrequencyDatabaseHandler::Init(const HighFrequencyDatabaseDescription& database, bool withBlendshapes, bool preload,
                                        const std::shared_ptr<TaskThreadPool>& taskThreadPool)
{
    // A joints-only rig must take the joints-only DNAs: a full high-frequency DNA declares blendshape
    // channels the rig does not have, and pairing the two makes dnac2::Rig construction fail.
    const auto& paths = database.GetOrderedHighFrequencyDnaPaths(withBlendshapes);

    std::lock_guard<std::mutex> lock(m->requestMutex);
    m->Reset();
    m->withBlendshapes = withBlendshapes;
    m->dnaCount = (int)paths.size();

    // A description with no joints-only set leaves this empty. That is not an error here - the rig only
    // needs one when an id is actually requested - so open nothing and let GetDnaReader report it.
    if (m->dnaCount == 0)
    {
        m->preloaded = preload;
        return;
    }

    m->filestreams.resize(m->dnaCount);
    m->readers.resize(m->dnaCount);

    m->layersToLoad = withBlendshapes ? dna::DataLayer::All : dna::DataLayer::Behavior | dna::DataLayer::GeometryWithoutBlendShapes;

    m->paths = paths;
    m->errors.assign(m->dnaCount, std::string());
    m->preloaded = preload;

    // Without preloading nothing is opened here: a DNA from a host resource loader (e.g. a UE pak) is opened as a
    // memory copy of the whole file, so opening them all would hold every DNA in memory whether it is used or not.
    if (!preload)
    {
        return;
    }

    // A DNA that cannot be opened (or read, when preloading) leaves its reader null and is reported by GetDnaReader,
    // so only a request for that id fails (as when the files are opened on request). Throwing here would fail the whole
    // database for one bad DNA.
    auto initStreams = [&](int start, int end)
        {
            for (int i = start; i < end; ++i)
            {
                m->Open(i);
            }
        };

    if (taskThreadPool)
    {
        taskThreadPool->AddTaskRangeAndWait(m->dnaCount, initStreams);
    }
    else
    {
        initStreams(0, m->dnaCount);
    }

    auto loadReaders = [&](int start, int end)
        {
            for (int i = start; i < end; ++i)
            {
                if (m->readers[i])
                {
                    m->Read(i);
                }
            }
        };

    if (taskThreadPool)
    {
        taskThreadPool->AddTaskRangeAndWait(m->dnaCount, loadReaders);
    }
    else
    {
        loadReaders(0, m->dnaCount);
    }
}

int HighFrequencyDatabaseHandler::NumDnas() const
{
    return m->dnaCount;
}

dna::Reader* HighFrequencyDatabaseHandler::GetDnaReader(int id) const
{
    // Reached only when a high-frequency id was actually requested, so failing here leaves every run that
    // does not use one working unchanged.
    if (m->dnaCount == 0)
    {
        CARBON_CRITICAL("High frequency DNA {} was requested but this database has no {} set. A joints-only "
                        "rig cannot use the full high frequency DNAs: they declare blendshape channels the rig "
                        "does not have, so rig construction fails. Generate a joints-only set with DnaJointsOnly "
                        "and add \"hf_dnas_joints_only\" to the high frequency database description.",
                        id,
                        m->withBlendshapes ? "high frequency" : "joints-only high frequency");
    }

    if ((id < 0) || (id >= m->dnaCount))
    {
        CARBON_CRITICAL("High frequency DNA index {} is out of range; the database has {} entries.", id, m->dnaCount);
    }

    if (m->preloaded)
    {
        if (!m->readers[id])
        {
            CARBON_CRITICAL("failed to open high frequency DNA {}{}", m->paths[id], m->errors[id].empty() ? std::string() : ": " + m->errors[id]);
        }
        return m->readers[id];
    }

    // opened and read on the first request; a DNA that failed is tried again on the next one
    std::lock_guard<std::mutex> lock(m->requestMutex);
    if (!m->readers[id])
    {
        m->errors[id].clear();
        m->Open(id);
        if (!m->readers[id])
        {
            CARBON_CRITICAL("failed to open high frequency DNA {}{}", m->paths[id], m->errors[id].empty() ? std::string() : ": " + m->errors[id]);
        }
        m->Read(id);
        if (!m->readers[id])
        {
            CARBON_CRITICAL("failed to read high frequency DNA {}: {}", m->paths[id], m->errors[id]);
        }
    }

    return m->readers[id];
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)

#endif // TITAN_WITH_AUTORIGGING
