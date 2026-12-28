// The next header of the standard library defines its containers one namespace
// deeper, in std::__standard, where nothing else looks for them. It is the way
// libstdc++ makes room for its own debug containers.
#pragma push_macro("_GLIBCXX_BEGIN_NAMESPACE_CONTAINER")
#pragma push_macro("_GLIBCXX_END_NAMESPACE_CONTAINER")
#pragma push_macro("_GLIBCXX_STD_C")
#undef _GLIBCXX_BEGIN_NAMESPACE_CONTAINER
#undef _GLIBCXX_END_NAMESPACE_CONTAINER
#undef _GLIBCXX_STD_C
#define _GLIBCXX_BEGIN_NAMESPACE_CONTAINER namespace __standard {
#define _GLIBCXX_END_NAMESPACE_CONTAINER }
#define _GLIBCXX_STD_C std::__standard
