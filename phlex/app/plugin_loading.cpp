#include "phlex/app/plugin_loading.hpp"

#include "phlex/app/plugin_resource.hpp"
#include "phlex/configuration.hpp"
#include "phlex/core/framework_graph.hpp"
#include "phlex/core/graph_proxy.hpp"
#include "phlex/core/resource/catalog.hpp" // only for registered GIL resource
#include "phlex/driver.hpp"
#include "phlex/metaprogramming/type_deduction.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/module.hpp"
#include "phlex/resource.hpp"
#include "phlex/source.hpp"

#include <boost/algorithm/string/split.hpp>
#include <boost/dll/shared_library.hpp>
#include <boost/dll/shared_library_load_mode.hpp>
#include <boost/json/object.hpp>
#include <boost/json/value_to.hpp>
#include <fmt/format.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace std::string_literals;

namespace phlex::detail {

  namespace {
    constexpr std::string_view pymodule_name{"pymodule"};

    // The label of a module or source becomes the plugin label of every algorithm that it
    // registers. Checking it where the user wrote it lets the message name the configuration
    // section, which the algorithm-name error raised later could not.
    void verify_label(std::string_view section, std::string const& label)
    {
      try {
        experimental::identifier const checked{label};
      } catch (std::invalid_argument const&) {
        throw std::invalid_argument{fmt::format(
          "Invalid label {:?} for an entry in \"{}\": it {}", label, section, identifier_rule)};
      }
    }

    // The shared_library member in each wrapper struct keeps the loaded .so
    // alive for the lifetime of the wrapper.  If it goes out of scope, the
    // library is unloaded and the stored function pointer becomes invalid.
    struct module_plugin {
      boost::dll::shared_library lib;
      internal::module_creator_t* fn{};

      void operator()(module_graph_proxy<void_tag> const& proxy, configuration const& config) const
      {
        fn(proxy, config);
      }
    };

    struct source_plugin {
      boost::dll::shared_library lib;
      internal::source_creator_t* fn{};

      void operator()(graph_registration_bundle bundle, configuration const& config) const
      {
        fn(bundle, config);
      }
    };

    struct resource_plugin {
      boost::dll::shared_library lib;
      internal::resource_creator_t* fn{};

      void operator()(resources_graph_proxy const& proxy, configuration const& config) const
      {
        fn(proxy, config);
      }
    };

    struct driver_plugin {
      boost::dll::shared_library lib;
      internal::driver_shim_t* fn{};

      void operator()(driver_proxy const& proxy,
                      configuration const& config,
                      driver_bundle* out) const
      {
        fn(proxy, config, out);
      }
    };

    // NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
    std::vector<module_plugin> create_module;
    std::vector<source_plugin> create_source;
    std::vector<resource_plugin> create_resources;
    std::optional<driver_plugin> create_driver;
    // NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)

    template <typename CreatorT>
    std::pair<boost::dll::shared_library, CreatorT*> plugin_loader(std::string const& spec,
                                                                   std::string const& symbol_name)
    {
      // Called during single-threaded graph construction
      char const* plugin_path_ptr =
        std::getenv("PHLEX_PLUGIN_PATH"); // NOLINT(concurrency-mt-unsafe)
      if (!plugin_path_ptr) {
        throw std::runtime_error("PHLEX_PLUGIN_PATH has not been set.");
      }

      std::vector<std::string> subdirs;
      boost::split(subdirs, plugin_path_ptr, [](char const character) { return character == ':'; });

      // TODO: Need to test to ensure that first match wins.
      for (auto const& subdir : subdirs) {
        std::filesystem::path shared_library_path{subdir};
        shared_library_path /= "lib" + spec + ".so";
        if (exists(shared_library_path)) {
          // Load pymodule with rtld_global to make Python symbols available to extension modules
          // (e.g., NumPy). Load all other plugins with rtld_local (default) to avoid symbol collisions.
          auto const load_mode = (spec == pymodule_name) ? boost::dll::load_mode::rtld_global
                                                         : boost::dll::load_mode::default_mode;
          boost::dll::shared_library lib{shared_library_path, load_mode};
          auto* fn = &lib.get<CreatorT>(symbol_name);
          return {std::move(lib), fn};
        }
      }
      throw std::runtime_error("Could not locate library with specification '"s + spec +
                               "' in any directories on PHLEX_PLUGIN_PATH."s);
    }
  }

  namespace internal {
    boost::json::object adjust_config(std::string const& label, boost::json::object raw_config)
    {
      raw_config["module_label"] = label;

      // Automatically specify the 'pymodule' Phlex plugin if the 'py' parameter is specified
      if (auto const* py = raw_config.if_contains("py")) {
        if (auto const* cpp = raw_config.if_contains("cpp")) {
          std::string msg = fmt::format("Both 'cpp' and 'py' parameters specified for {}", label);
          if (auto const* cpp_value = cpp->if_string()) {
            msg += fmt::format("\n  - cpp: {}", std::string_view(*cpp_value));
          }
          if (auto const* py_value = py->if_string()) {
            msg += fmt::format("\n  - py: {}", std::string_view(*py_value));
          }
          throw std::runtime_error(msg);
        }
        raw_config["cpp"] = pymodule_name;
      }

      return raw_config;
    }
  }

  void load_module(framework_graph& g, std::string const& label, boost::json::object raw_config)
  {
    verify_label("modules", label);
    auto const adjusted_config = internal::adjust_config(label, std::move(raw_config));

    auto const& spec = value_to<std::string>(adjusted_config.at("cpp"));
    auto [lib, fn] = plugin_loader<internal::module_creator_t>(spec, "create_module");
    auto& creator = create_module.emplace_back(module_plugin{.lib = std::move(lib), .fn = fn});

    configuration const config{adjusted_config};
    if (adjusted_config.if_contains("py")) {
      // Automatically add the gil_resource to be available for transform registration
      // Note: this is probably not a long-time place for "framework-internal resources,"
      // which more likely should be "always available." This place is simply chosen for
      // now to keep this resource outside of C++-only workflows.
      // Note: since there's currently no way of checking whether a resource is already
      // registered, this code simply tries registration and ignores the exception if any.
      try {
        auto bundle = g.registration_bundle(config);
        bundle.resources.add_serialized<phlex::detail::gil_resource>();
      } catch (std::runtime_error const&) { // NOLINT(bugprone-empty-catch)
        // ignored: resource already registered, not an error
      }
    }
    creator(g.module_proxy(config), config);
  }

  void load_resource(framework_graph& g, std::string const& label, boost::json::object raw_config)
  {
    auto const adjusted_config = internal::adjust_config(label, std::move(raw_config));

    auto const* cpp = adjusted_config.if_contains("cpp");
    if (not cpp) {
      throw std::runtime_error(
        fmt::format("Missing 'cpp' parameter for {} -- only C++ resources are supported.", label));
    }
    auto const& spec = value_to<std::string>(*cpp);
    auto [lib, fn] = plugin_loader<internal::resource_creator_t>(spec, "create_resources");
    auto& creator = create_resources.emplace_back(resource_plugin{.lib = std::move(lib), .fn = fn});

    configuration const config{adjusted_config};
    auto const proxy = resources_graph_proxy{g.registration_bundle(config)};
    creator(proxy, config);
  }

  void load_source(framework_graph& g, std::string const& label, boost::json::object raw_config)
  {
    verify_label("sources", label);
    auto const adjusted_config = internal::adjust_config(label, std::move(raw_config));

    auto const& spec = value_to<std::string>(adjusted_config.at("cpp"));
    auto [lib, fn] = plugin_loader<internal::source_creator_t>(spec, "create_source");
    auto& creator = create_source.emplace_back(source_plugin{.lib = std::move(lib), .fn = fn});

    // TODO: Should probably use the parameter name (e.g.) 'plugin_label' instead of
    //        'module_label', but that requires adjusting other parts of the system
    //        (e.g. make_node_name).
    // adjusted_config["module_label"] = label;       // already set by adjust_config

    configuration const config{adjusted_config};
    creator(g.registration_bundle(config), config);
  }

  void load_driver(framework_graph& g, boost::json::object const& raw_config)
  {
    configuration const config{raw_config};
    auto const& spec = config.get<std::string>("cpp");
    auto const required_sources = config.get<std::vector<std::string>>("uses_sources", {});
    // False positive: clang-analyzer cannot trace ownership through Boost's is_any_of<char>
    // internal reference counting in classification.hpp.
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks,clang-analyzer-cplusplus.NewDelete)
    auto [lib, fn] = plugin_loader<internal::driver_shim_t>(spec, "create_driver");
    create_driver.emplace(driver_plugin{.lib = std::move(lib), .fn = fn});
    driver_bundle result;
    (*create_driver)(g.driver_proxy(required_sources), config, &result);
    g.add_driver(result);
  }
}
