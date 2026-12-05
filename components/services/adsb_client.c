// 공개 ADS-B API 클라이언트 (adsb_client.h). 제공자마다 URL 형식만 다르고 응답 형식은 같다.
//   adsb.fi : GET https://opendata.adsb.fi/api/v3/lat/{lat}/lon/{lon}/dist/{nm}   (최대 250 NM, 1 req/s)
//   adsb.lol: GET https://api.adsb.lol/v2/point/{lat}/{lon}/{nm}                    (최대 250 NM)

#include "adsb_client.h"
#include "adsb_parse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "net.h"

#define URL_MAX         160
#define RADIUS_MAX_NM   250

static const char *TAG = "adsb";

const char *adsb_source_name(data_source_t src)
{
    return src == DATA_SOURCE_ADSB_LOL ? "adsb.lol" : "adsb.fi";
}

const char *adsb_source_attribution(data_source_t src)
{
    return src == DATA_SOURCE_ADSB_LOL ? "Aircraft: adsb.lol (https://adsb.lol)"
                                       : "Aircraft: adsb.fi (https://adsb.fi)";
}

esp_err_t adsb_fetch(data_source_t src, double lat, double lon, int radius_nm, const geo_bounds_t *bounds, int max,
                     aircraft_snapshot_t *out, int *in_range, int *http_status)
{
    *http_status = 0;
    *in_range = 0;
    if (!(lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180) || radius_nm < 1) {
        return ESP_ERR_INVALID_ARG;
    }
    if (radius_nm > RADIUS_MAX_NM) {
        radius_nm = RADIUS_MAX_NM;
    }
    if (max < 1) max = 1;
    if (max > APP_MAX_AIRCRAFT) max = APP_MAX_AIRCRAFT;

    char url[URL_MAX];
    if (src == DATA_SOURCE_ADSB_LOL) {
        snprintf(url, sizeof(url), "https://api.adsb.lol/v2/point/%.4f/%.4f/%d", lat, lon, radius_nm);
    } else {
        snprintf(url, sizeof(url), "https://opendata.adsb.fi/api/v3/lat/%.4f/lon/%.4f/dist/%d", lat, lon, radius_nm);
    }

    int64_t t0 = esp_timer_get_time();
    char *body = NULL;
    size_t len = 0;
    esp_err_t err = http_get_alloc(url, "Accept: application/json", &body, &len, http_status);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "GET %s: %s (%d ms)", url, esp_err_to_name(err), ms);
        return err;
    }
    if (*http_status != 200) {
        char detail[96];
        adsb_parse_error(body, detail, sizeof(detail));
        ESP_LOGW(TAG, "GET %s: HTTP %d %s (%d ms)", url, *http_status, detail, ms);
        free(body);
        return ESP_FAIL;
    }

    const adsb_filter_t filter = {
        .center_lat = lat,
        .center_lon = lon,
        .bounds = bounds,
        .skip_ground_vehicles = true,
    };
    time_t now = 0;
    int64_t t1 = esp_timer_get_time();
    int n = adsb_parse_aircraft(body, &filter, out->items, max, in_range, &now);
    free(body);
    if (n < 0) {
        ESP_LOGW(TAG, "%s: bad response (%u bytes)", adsb_source_name(src), (unsigned)len);
        return ESP_ERR_INVALID_RESPONSE;
    }
    out->count = n;
    time_t local = time(NULL);
    out->fetched_at = now > 0 ? now : local > 1700000000 ? local : 0;
    ESP_LOGD(TAG, "%u bytes, %d/%d aircraft, GET %d ms, parse %d ms", (unsigned)len, n, *in_range, ms,
             (int)((esp_timer_get_time() - t1) / 1000));
    return ESP_OK;
}
