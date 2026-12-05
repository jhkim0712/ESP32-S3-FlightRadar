# The parser source is compiled directly so the test does not pull in the
# services component (net, ota, app_state, ...).
set(fixtures
    ../fixtures/airport_essa_full.json
    ../fixtures/airport_edge.json
    ../fixtures/airport_no_coords.json
    ../fixtures/positions_full.json
    ../fixtures/positions_edge.json
    ../fixtures/positions_empty.json
    ../fixtures/positions_bad_data.json
    ../fixtures/usage_24h.json
    ../fixtures/error_401.json
    ../fixtures/error_402.json
    ../fixtures/error_404.json
    ../fixtures/error_429.json
)

idf_component_register(
    SRCS "test_main.c" "test_fr24_parse.c" "../../components/services/fr24_parse.c"
    INCLUDE_DIRS "." "../../components/services/include" "../../components/app_core/include"
    REQUIRES unity
    EMBED_TXTFILES ${fixtures}
)
