// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/Math.h>
#include <carbon/utils/Timer.h>
#include <carbon/io/NpyFileFormat.h>
#include <ts/model_data_provider_interface.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

namespace detail {
    // default lock policy for load_npy_model_data
    struct load_npy_model_data_no_concurrency_policy {

        using lock_t = void*;
        static lock_t lock_shared() {
            return {};
        }
        static lock_t lock_unique() {
            return {};
        }

        static void raise_critical_error() {
        }

        static bool critical_error_signal_set() {
            return false;
        }
    };
}

//
// load npy model data and allocate a Model_Data instance for it
//
// If the data is loaded as cached the result might not be available immediately and it is the caller's responsibility to 
// check (and potentially wait) for the data to be available by checking ts::Model_Data::is_available()
//  
// ConcurrencyPolicy is a policy that dictates how locking and error signals are handled and is a choice left to the implementor 
// (of IModel_Data_Provider for example).
// 
// ERROR HANDLING
//  * Any file open or load issue is considered "critical" but what this means is delegated to the ConcurrencyPolicy implementation
//  * No exceptions are thrown, but an empty Model_Data instance is returned on error
// 
// key is a hash value or Model_Data::nullkey if the data should NOT be cached
// 
template<typename T = float, typename ConcurrencyPolicy = detail::load_npy_model_data_no_concurrency_policy>
    inline Model_Data load_npy_model_data(const std::string& npy_path, Model_Data::key_t key=Model_Data::nullkey, int character_id=-1)
{
    FILE* pFile = nullptr;
#ifdef _MSC_VER
    if (fopen_s(&pFile, npy_path.c_str(), "rb") == 0 && pFile != nullptr) {
#else
    pFile = fopen(npy_path.c_str(), "rb");
    if (pFile) {
#endif

        TITAN_NAMESPACE::npy::NPYHeader header;
        TITAN_NAMESPACE::npy::LoadNPYRawHeader(pFile, header);

        const std::vector<int>& shape = header.m_shape;

        if (shape.size() > 2) {
            ConcurrencyPolicy::raise_critical_error();
            fclose(pFile);
            CARBON_CRITICAL("Only 1D and 2D arrays are supported.");
        }

        int n_rows = static_cast<int>(shape[0]);
        int n_cols = 1;
        if (shape.size() == 2) {
            n_cols = static_cast<int>(shape[1]);
        }
        if (sizeof(T) != header.DataTypeSize())
        {
            ConcurrencyPolicy::raise_critical_error();
            fclose(pFile);
            CARBON_CRITICAL("Mismatching type.");
        }

        static_assert(std::is_same<T, float>::value || std::is_same<T, uint16_t>::value || std::is_same<T, uint8_t>::value, "Matrix element type not implemented!");

        ts::Model_Data result;
        if (key != Model_Data::nullkey) {
            auto lock = ConcurrencyPolicy::lock_unique();
            (void)lock;
            // check that this hasn't been cached by another thread in the meantime
            result = Model_Data::get_cached(key);
            if (!result) {
                result = Model_Data::allocate_cached(key, n_cols, (character_id >= 0 ? 1 : n_rows), sizeof(T), 1);
            }
            else {
                // another thread is loading the data so we'll just close the file and return
                // NOTE: the caller must wait for the data to become available before use by checking Model_Data.is_available()
                fclose(pFile);
                return result;
            }
        }
        else {
            auto lock = ConcurrencyPolicy::lock_shared();
            (void)lock;
            result = Model_Data::allocate(n_cols, n_rows, sizeof(T), 1);
        }

        if (character_id >= 0)
        { 
            // seek to the row corresponding to the character id
            if (fseek(pFile, character_id * n_cols * sizeof(T), SEEK_CUR)) {
                ConcurrencyPolicy::raise_critical_error();
                fclose(pFile);
                CARBON_CRITICAL("Failure to read NPY data");
            }
        }

        if(fread(result.data<void*>(), 1, result.allocation_size(), pFile) != result.allocation_size()) {
            // wether this is a eof or an actual error matters less at this point, we need to signal that the read has failed regardless
            ConcurrencyPolicy::raise_critical_error();
            fclose(pFile);
            CARBON_CRITICAL("Failure to read NPY data");
        }
        
        // this ignores nullkey entries
        result.make_available();

        fclose(pFile);
        return result;
    }
    // file not found or can't be opened; treat as critical 
    ConcurrencyPolicy::raise_critical_error();
    CARBON_CRITICAL("Failure to read NPY data");
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
