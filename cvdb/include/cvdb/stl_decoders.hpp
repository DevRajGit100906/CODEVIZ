#pragma once
#include <string>
namespace cvdb {
enum class StdKind { None, String, Vector, Map, Set, Unordered, UnorderedSet, Deque, List, ForwardList, Adaptor, Array, Tuple, UniquePtr, SharedPtr, Optional, VectorIter, TreeIter, ListIter, HashIter, DequeIter, Bitset, Pair };
StdKind std_kind(const std::string &template_base);
}
