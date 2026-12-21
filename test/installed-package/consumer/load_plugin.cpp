#include <dlfcn.h>

#include <iostream>

int main(int argc, char** argv)
{
  if (argc != 3) {
    std::cerr << "Expected a plugin path and entry-point name\n";
    return 1;
  }
  void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  if (!library) {
    std::cerr << argv[1] << ": " << dlerror() << '\n';
    return 1;
  }
  dlerror();
  void* entrypoint = dlsym(library, argv[2]);
  char const* error = dlerror();
  if (error || !entrypoint) {
    std::cerr << argv[2] << ": " << (error ? error : "null entry point") << '\n';
    dlclose(library);
    return 1;
  }
  if (dlclose(library) != 0) {
    std::cerr << dlerror() << '\n';
    return 1;
  }
}
