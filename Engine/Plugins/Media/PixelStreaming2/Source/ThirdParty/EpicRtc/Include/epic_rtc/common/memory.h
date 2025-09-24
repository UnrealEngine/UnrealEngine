// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

//
// Interface passing custom memory allocator to EpicRtc, note that new and delete still need to be overridden to use it
// Additionally the callstack system is defined here, which makes use of hooks in the allocator interface to allow
// a caller to include epicrtc allocations in it's own tracking system (eg Unreal Insights). A default system is also
// provided (default_memory_impl.h) to allow tracking and leak detection for anything statically linking epicrtc (eg tests).
// Note the distinction between the scope name (the actual function identifying leaks) and the tag (a collective owner
// all allocations of a given system to be collectively summed)
//

#include <cstdint>

#define EPICRTC_PRIVATE_STR(Token) #Token
#define EPICRTC_STR(Token) EPICRTC_PRIVATE_STR(Token)
#define EPICRTC_LOCATION __FILE__ ":" EPICRTC_STR(__LINE__)
#define EPICRTC_PRIVATE_JOIN(TokenA, TokenB) TokenA##TokenB
#define EPICRTC_JOIN(TokenA, TokenB) EPICRTC_PRIVATE_JOIN(TokenA, TokenB)

#if !defined(EPICRTC_ENABLE_CALLSTACK)
    #define EPICRTC_CALLSTACK_TAG(tagVar, scopeName)
    #define EPICRTC_CALLSTACK_TAG_EXTERN(tagVar)
    #define EPICRTC_CALLSTACK(...)
    #define EPICRTC_CALLSTACK_LITERAL(name, ...)
    #define EPICRTC_CALLSTACK_DEBUG(msg, ...)
    #define EPICRTC_CALLSTACK_KNOWN_LEAK(msg, ...)
#else
    #define EPICRTC_CALLSTACK_TAG(tagVar, scopeName) EpicRtcTagScope tagVar(scopeName)
    #define EPICRTC_CALLSTACK_TAG_EXTERN(tagVar) extern EpicRtcTagScope tagVar
    #define EPICRTC_CALLSTACK(...) EpicRtcCallstack EPICRTC_JOIN(_EpicRtcScope_, __LINE__)(EPICRTC_LOCATION __VA_OPT__(, &__VA_ARGS__));
    #define EPICRTC_CALLSTACK_LITERAL(name, ...) EpicRtcCallstack EPICRTC_JOIN(_EpicRtcScope_, __LINE__)(name __VA_OPT__(, &__VA_ARGS__));
    #define EPICRTC_CALLSTACK_DEBUG(msg, ...) EpicRtcCallstack EPICRTC_JOIN(_EpicRtcScope_, __LINE__)(EPICRTC_LOCATION __VA_OPT__(, &__VA_ARGS__), EpicRtcMemoryFlag::DEBUG, msg);
    #define EPICRTC_CALLSTACK_KNOWN_LEAK(msg, ...) EpicRtcCallstack EPICRTC_JOIN(_EpicRtcScope_, __LINE__)(EPICRTC_LOCATION __VA_OPT__(, &__VA_ARGS__), EpicRtcMemoryFlag::KNOWN_LEAK, msg);
#endif
#define EPICRTC_LOCALSTACK_BYTES 16  // Amount of stackspace reserved for Entry/Exit functions to hold state for their scope

// Interface for defining custom allocation functions
class EpicRtcMemoryInterface
{
public:
    [[nodiscard]] virtual void* Allocate(uint64_t size, uint64_t alignment, const char* tag) = 0;
    [[nodiscard]] virtual void* Reallocate(void* pointer, uint64_t size, uint64_t alignment, const char* tag) = 0;
    virtual void Free(void* pointer) = 0;
    virtual ~EpicRtcMemoryInterface() = default;

    // Optional extry/exit functions used to hook into Unreal LLM
    virtual bool SupportsEntryExit() const { return false; }
    virtual void Entry(const char* inTagName, void* volatile* inLocalStatic, char inLocalStackStorage[EPICRTC_LOCALSTACK_BYTES]) {}
    virtual void Exit(char inLocalStackStorage[EPICRTC_LOCALSTACK_BYTES]) {}
};

// Class to hold info specific to attributing allocation memory to a module/tag
class EpicRtcTagScope
{
public:
    EpicRtcTagScope(const char* inTag)
        : _tag(inTag), _localStaticStorage(nullptr) {}
    const char* _tag;
    void* _localStaticStorage;  // For use by Entry/Exit routines to retain state
};

// EnumFlag for adding extra information to the memory tracking
enum class EpicRtcMemoryFlag : uint8_t
{
    NONE = 0 << 0,
    DEBUG = 1 << 1,
    KNOWN_LEAK = 1 << 2,
};
inline EpicRtcMemoryFlag operator&(EpicRtcMemoryFlag a, EpicRtcMemoryFlag b)
{
    return (EpicRtcMemoryFlag)(int(a) & int(b));
}
inline EpicRtcMemoryFlag operator|(EpicRtcMemoryFlag a, EpicRtcMemoryFlag b)
{
    return (EpicRtcMemoryFlag)(int(a) | int(b));
}

// Class for holding stack of scope names, and optionally tags used to identify allocations
class EpicRtcCallstack
{
public:
    // Constructor handled by EPICRTC_CALLSTACK macros
    EpicRtcCallstack(const char* inScopeName, EpicRtcTagScope* inTagScope = nullptr, EpicRtcMemoryFlag inFlags = EpicRtcMemoryFlag::NONE, const char* inLeakMsg = nullptr)
    {
        _scopeName = inScopeName;
        _tagScope = inTagScope ? inTagScope : nullptr;
        _prev = _head;
        _head = this;
        _flags = inFlags;
        _msg = inLeakMsg;
        if (_mem && callEntryExit && _tagScope)
        {
            _mem->Entry(inTagScope->_tag, &inTagScope->_localStaticStorage, _localStackStorage);
        }
    }
    EpicRtcCallstack(const char* inScopeName, EpicRtcMemoryFlag inFlags, const char* inLeakMsg)
        : EpicRtcCallstack(inScopeName, nullptr, inFlags, inLeakMsg) {}

    // Pop the stack
    ~EpicRtcCallstack()
    {
        if (_mem && callEntryExit && _tagScope)
        {
            _mem->Exit(_localStackStorage);
        }
        _head = _prev;
    }

    // Assign the memory interface to relay callstack entry/exit's
    static void SetMemoryInterface(EpicRtcMemoryInterface* InMemInterface)
    {
        _mem = InMemInterface;
        callEntryExit = (_mem) ? _mem->SupportsEntryExit() : false;
    }

    // Get the current scope name, or if passing a non-zero depth, ancestors for a call stack
    // Will return passed in inNoScopeValue if no scope defined or inDepth is beyond limits
    static const char* GetScopeName(const char* inNoScopeValue = nullptr, uint32_t inDepth = 0)
    {
        EpicRtcCallstack* Cur = _head;
        while (Cur && inDepth > 0)
        {
            Cur = Cur->_prev;
            --inDepth;
        }
        return Cur ? Cur->_scopeName : inNoScopeValue;
    }

    // Get the current tag for memory tracking, returning inNoTagValue if no tag found
    static const char* GetTag(const char* inNoTagValue = nullptr)
    {
        for (EpicRtcCallstack* Cur = _head; Cur; Cur = Cur->_prev)
        {
            if (Cur->_tagScope)
            {
                return Cur->_tagScope->_tag;
            }
        }
        return inNoTagValue;
    }

    // Get the current msg for known leaks, returning empty string if no tag found
    static const char* GetMsg()
    {
        if (_head && _head->_flags != EpicRtcMemoryFlag::NONE && _head->_msg)
        {
            return _head->_msg;
        }
        return "";
    }

    // Get whether the current scope is a known leak for tracker reporting purposes
    // Currently a known-leak scope won't affect sub-scopes
    static EpicRtcMemoryFlag GetFlags()
    {
        return (_head) ? _head->_flags : EpicRtcMemoryFlag::NONE;
    }

protected:
    static EpicRtcMemoryInterface* _mem;
    static thread_local EpicRtcCallstack* _head;
    static bool callEntryExit;
    static EpicRtcTagScope _notag;

    EpicRtcCallstack* _prev;
    const char* _scopeName;
    const char* _msg;
    EpicRtcMemoryFlag _flags;
    EpicRtcTagScope* _tagScope;                         // Current tag for allocation tracking in Unreal Insight
    char _localStackStorage[EPICRTC_LOCALSTACK_BYTES];  // Some stack space for the Entry/Exit functions to hold state for the duration
};
