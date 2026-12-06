# The pure-C sources under test are compiled directly so the test does not
# pull in the services/map components (net, ota, app_state, tasks, ...).
set(fixtures
    ../fixtures/adsb_point.json
    ../fixtures/adsb_empty.json
    ../fixtures/adsb_bad_ac.json
    ../fixtures/adsb_error.json
    ../fixtures/airports_sample.tsv
)

idf_component_register(
    SRCS "test_main.c" "test_adsb_parse.c" "test_airport_geo.c" "test_ac_track.c" "test_recent_airports.c"
         "../../components/services/adsb_parse.c"
         "../../components/services/airport_db.c"
         "../../components/map/geo.c"
         "../../components/map/ac_track.c"
         "../../components/storage/recent_airports.c"
    INCLUDE_DIRS "." "../../components/services/include" "../../components/map/include"
                 "../../components/storage/include"
                 "../../components/app_core/include"
    REQUIRES unity
    EMBED_TXTFILES ${fixtures}
)
