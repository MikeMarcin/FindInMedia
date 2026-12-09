#include <fim/core.hpp>
int main()
{
	const auto query = fim::plan_query("rollback networking", fim::search_mode::phrase);
	return query.Match == "\"rollback networking\"" ? 0 : 1;
}
