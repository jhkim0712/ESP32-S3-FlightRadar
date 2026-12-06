# The pure-C sources under test are compiled directly so the test does not
# pull in the services/map components (net, ota, app_state, tasks, ...).
set(fixtures
    ../fixtures/adsb_point.json
    ../fixtures/adsb_empty.json
    ../fixtures/adsb_bad_ac.json
    ../fixtures/adsb_error.json
    ../fixtures/airports_sample.tsv
)
# PNG tiles made by ../fixtures/make_png_fixtures.py (binary, no NUL added)
set(png_fixtures
    ../fixtures/tile_pal8.png
    ../fixtures/tile_pal4.png
    ../fixtures/tile_rgb.png
    ../fixtures/tile_rgba.png
    ../fixtures/tile_small.png
)

idf_component_register(
    SRCS "test_main.c" "test_adsb_parse.c" "test_airport_geo.c" "test_ac_track.c" "test_settings_logic.c"
         "test_png_tile.c"
         "../../components/services/adsb_parse.c"
         "../../components/services/airport_db.c"
         "../../components/map/geo.c"
         "../../components/map/ac_track.c"
         "../../components/map/png_tile.c"
         "../../components/storage/settings_logic.c"
    INCLUDE_DIRS "." "../../components/services/include" "../../components/map/include"
                 "../../components/storage/include"
                 "../../components/app_core/include"
    REQUIRES unity esp_psram   # esp_psram: PSRAM for the PNG decoder test (sdkconfig.defaults)
    EMBED_TXTFILES ${fixtures}
    EMBED_FILES ${png_fixtures}
)
