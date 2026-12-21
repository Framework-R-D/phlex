#include "phlex/module.hpp"

#include "phlex/concurrency.hpp"
#include "phlex/configuration.hpp"
#include "phlex/experimental/product_store.hpp"
#include "phlex/handle.hpp"
#include "phlex/product_selector.hpp"
#include "require_cxx23.hpp"

#include <atomic>
#include <tuple>
#include <utility>

namespace {
  class offset_algorithm {
  public:
    explicit offset_algorithm(int offset) : offset_{offset} {}

    int transform(int value) const { return value + offset_; }
    void observe(phlex::handle<int> value) { total_ += *value; }

  private:
    int offset_;
    int total_{};
  };

  class sequence {
  public:
    explicit sequence(int limit) : limit_{limit} {}

    static int initial_value() { return 0; }
    bool predicate(int value) const { return value < limit_; }
    static auto unfold(int value) { return std::pair{value + 1, value}; }

  private:
    int limit_;
  };
}

PHLEX_REGISTER_ALGORITHMS(m, config)
{
  auto const input =
    phlex::product_selector{.creator = "input", .layer = "event", .suffix = "value"};
  auto const result =
    phlex::product_selector{.creator = "increment", .layer = "event", .suffix = "result"};
  auto const offset = config.get<int>("offset", 1);
  m.transform(
     "increment", [offset](int value) { return value + offset; }, phlex::concurrency::unlimited)
    .input_family(input)
    .output_product_suffixes("result");

  m.transform(
     "combine",
     [](int a, int b) { return std::tuple{a + b, a - b}; },
     phlex::concurrency::unlimited)
    .input_family(input, result)
    .output_product_suffixes("sum", "difference");

  m.predicate(
     "positive", [](int value) { return value > 0; }, phlex::concurrency::unlimited)
    .input_family(input);
  m.observe(
     "observe_positive", [](int) {}, phlex::concurrency::unlimited)
    .input_family(result)
    .experimental_when("positive");

  m.output("output", [](phlex::experimental::product_store const& store) { (void)store.index(); });

  m.fold(
     "total",
     [](std::atomic<int>& total, int value) { total += value; },
     phlex::concurrency::unlimited,
     "job")
    .input_family(input)
    .output_product_suffixes("sum");

  m.unfold<sequence>(
     "sequence", &sequence::predicate, &sequence::unfold, "child", phlex::concurrency::unlimited)
    .input_family(input)
    .output_product_suffixes("value");

  auto const bound = m.make<offset_algorithm>(offset);
  bound.transform("bound_increment", &offset_algorithm::transform, phlex::concurrency::serial)
    .input_family(input)
    .output_product_suffixes("result");
  bound.observe("bound_observe", &offset_algorithm::observe, phlex::concurrency::serial)
    .input_family(result);
}
