#include <fim/core.hpp>
int main() {
    const auto query = fim::plan_query("rollback networking", fim::SearchMode::phrase);
    return query.match == "\"rollback networking\"" ? 0 : 1;
}
