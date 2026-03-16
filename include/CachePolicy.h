#ifndef BM_CACHE_SYSTEM_CACHE_POLICY_H
#define BM_CACHE_SYSTEM_CACHE_POLICY_H

namespace BMCacheSystem
{

    template <typename Key, typename Value>
    class CachePolicy
    {
    public:
        virtual ~CachePolicy() = default;

        virtual void put(Key key, Value value) = 0;
        virtual bool get(Key key, Value &value) = 0;
        virtual Value get(Key key) = 0;
        virtual void purge() = 0;
    };

} // namespace BMCacheSystem

#endif // BM_CACHE_SYSTEM_CACHE_POLICY_H