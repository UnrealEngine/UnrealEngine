// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/Common.h>
#include <algorithm>
#include <memory>
#include <map>
#include <vector>
#include <atomic>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

/* 
* Bespoke data container and memory manager for model data used by TS
* This class manages memory allocated for matrices etc and each instance provides information similar to NPY arrays: rows, cols, word_size
*
* Memory managed by this class is either cached or uncached; 
* * Uncached model data is intended for data used by TS regardless of the specific character map being synthesised, i.e. PCA and mask data
* * Cached model data is intended for use by the large HF arrays specific to a character map being synthesised. This data is keyed (and can therefore be re-used without reloading) and can also 
*   be purged to reduce memory usage with the Model_Data::trim_cache function
* 
* See main_texturesynthesis.cpp and texture_model.cpp for examples of how this is used
*/
  struct Model_Data
{
    using key_t = uint64_t;        
    static const key_t nullkey = 0UL;
    
    Model_Data()
            : _rows(0),
            _cols(0),
            _word_size(0),
            _channels(0),
            _allocation_size(0),
            _data(nullptr),
            _loaded(nullptr)
        {}

        Model_Data(const Model_Data& rhs)
        {
            _rows = rhs._rows;
            _cols = rhs._cols;
            _word_size = rhs._word_size;
            _data = rhs._data;
            _allocation_size = rhs._allocation_size;
            _channels = rhs._channels;
            _loaded = rhs._loaded;
        }

        Model_Data& operator=(const Model_Data& rhs) {
            _rows = rhs._rows;
            _cols = rhs._cols;
            _word_size = rhs._word_size;
            _data = rhs._data;
            _allocation_size = rhs._allocation_size;
            _channels = rhs._channels;
            _loaded = rhs._loaded;
            return *this;
        }

    static Model_Data get_cached(key_t key_base) {
        if (_allocated_cached.find(key_base) != _allocated_cached.end()) {
            return _allocated_cached.at(key_base);
        }
        return {};
    }

        // allocate an uncached Model_Data instance 
        static Model_Data allocate(int cols, int rows, int word_size, int channels) {
            const size_t allocation_size = size_t(cols) * size_t(rows) * size_t(word_size) * size_t(channels);
            Model_Data result;
            {
                result._cols = cols;
                result._rows = rows;
                result._word_size = word_size;
                result._channels = channels;
                result._allocation_size = allocation_size;
                result._data = new char[result._allocation_size];
                _allocated.push_back(result);
            }
            return result;
        }

        // allocate a cached Model_Data instance identified by the given key
        

        /// <summary>
        /// allocate a cached Model_Data instance identified by the given key
        /// </summary>
        /// <param name="key_base">unique hash key</param>
        /// <param name="cols"></param>
        /// <param name="rows"></param>
        /// <param name="word_size"></param>
        /// <param name="channels"></param>
        /// <returns>a valid Model_Data object, or an empty one (test with bool operator)</returns>
        /// 
        /// NOTE: if the keyed entry already exists in the cache it is returned but if the shape of the stored data mismatches the return is an empty Model_Data instance
        /// TODO: this could be an assert, but we don't want to bomb out on it in here, or perhaps include carbon for CARBON_ASSERT?
        static Model_Data allocate_cached(key_t key_base, int cols, int rows, int word_size, int channels) {            
            
            if (_allocated_cached.find(key_base) != _allocated_cached.end()) {
                return _allocated_cached.at(key_base);
            }
        
            const size_t allocation_size = size_t(cols) * size_t(rows) * size_t(word_size) * size_t(channels);
            Model_Data result;
            _cached_allocation_size += allocation_size;
            result._cols = cols;
            result._rows = rows;
            result._word_size = word_size;
            result._channels = channels;
            result._allocation_size = allocation_size;
            result._data = new char[result._allocation_size];
            _allocated_cached.emplace(key_base, result);
            return result;
        }

    /// <summary>
    /// free all allocated memory
    /// </summary>
    /// after this call any Model_Data instance is invalid and access to its data will crash
    static void free_all() {
        for (auto& entry : _allocated) {
            delete[] entry._data;
        }
        _allocated.clear();
        for (auto& entry : _allocated_cached) {
            delete[] entry.second._data;
        }
        _allocated_cached.clear();
    }

        /// <summary>
        /// clears out cached items, if available, to drive the size of cached allocations down to or below the given ceiling
        /// </summary>
        /// NOTE: Only call this when no threads are using data, i.e. this can be done in serialized portions of the caller code ONLY
        /// <param name="max_cached_allocation_size"></param>
        static void trim_cache(size_t max_cached_allocation_size) {
            if (_cached_allocation_size > max_cached_allocation_size) {

                if (_allocated_cached.size() == 1) {
                    _cached_allocation_size -= _allocated_cached.begin()->second.allocation_size();
                    delete[] _allocated_cached.begin()->second._data;
                    _allocated_cached.clear();
                    return;
                }

            struct purge_candidate {
                key_t key;
                size_t size;
            };
            std::vector<purge_candidate> purge_candidates;
            for (const auto& entry : _allocated_cached) {
                purge_candidates.push_back({ entry.first, entry.second.allocation_size() });
            }
            std::sort(purge_candidates.begin(), purge_candidates.end(), [](const purge_candidate& lhs, const purge_candidate& rhs) {
                return lhs.size > rhs.size;
                });

                for (const auto& to_purge : purge_candidates) {
                    _cached_allocation_size -= to_purge.size;
                    _allocated_cached[to_purge.key]._loaded->store(false);
                    delete[] _allocated_cached[to_purge.key]._data;             
                    _allocated_cached.erase(to_purge.key);
                    if (_cached_allocation_size < max_cached_allocation_size) {
                        break;
                    }
                }
            }
        }


        void make_available() {
            if (_loaded) {
                _loaded->store(true);
            }
        }

        bool is_available() const {
            if (_loaded) {
                return _loaded->load();
            }
            return true;
        }

        operator bool() const {
            return _data != nullptr;
        }

    int cols() const {
        return _cols;
    }

    int rows() const {
        return _rows;
    }

    int word_size() const {
        return _word_size;
    }

    int channels() const {
        return _channels;
    }

    size_t allocation_size() const {
        return _allocation_size;
    }

    template<typename T>
    const T* data() const {
        return reinterpret_cast<const T*>(_data);
    }

    template<typename T>
    T* data() {
        return reinterpret_cast<T*>(_data);
    }

    bool reshape(int rows, int cols, int channels) {
        if (_rows * _cols * _channels != rows * cols * channels)
        {
            return false;
        }
        _rows = rows;
        _cols = cols;
        _channels = channels;
        return true;
    }

    private:
        int _rows;
        int _cols;
        int _word_size;
        int _channels;
        size_t _allocation_size;
        char* _data;        
        using shared_loaded_flag = std::shared_ptr<std::atomic<bool>>;
        shared_loaded_flag _loaded;

        using cached_allocations_t = std::map<Model_Data::key_t, Model_Data>;
        using allocations_t = std::vector<Model_Data>;

        static allocations_t _allocated;
        static cached_allocations_t _allocated_cached;
        static size_t _cached_allocation_size;
    };

/*
    Storage abstraction for TS model data
    Implement this to support different storage formats and access types
    See main_texturesynthesis.cpp for an example
*/
struct IModel_Data_Provider 
{
    enum class Data_Type
    {
        albedo,
        normal,
        pca_mu,
        pca_S,
        pca_T,
        pca_V,
        uv_mask,
        v_to_v_ui_map,
    };

        // load data for a character
        // map_id: id of textures to synthesize. For the HT dataset, we have: 0 -> Neutral; 1 -> Dynamic 1; 2 -> Dynamic 2; 3 -> Dynamic 3;
        // character_id: character HF data index
        virtual Model_Data load(Data_Type type, int map_id, int character_id) = 0;
        // load data for map_id 
        // map_id: id of textures to synthesize. For the HT dataset, we have: 0 -> Neutral; 1 -> Dynamic 1; 2 -> Dynamic 2; 3 -> Dynamic 3;
        virtual Model_Data load(Data_Type type, int map_id) = 0;
        // load general data (i.e. PCA)
        virtual Model_Data load(Data_Type type) = 0;
        // returns true if any previous load operation has failed (this may happen quietly)
        virtual bool has_error() = 0;
        // clears the internal error state of the provider, presumably after a reset or recovery
        virtual void clear_error_state() = 0;
    };
}