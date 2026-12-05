// 단위 테스트 앱 진입점: 부팅하면 등록된 모든 TEST_CASE 를 실행하고 결과를 시리얼로 출력한다.

#include "unity.h"

void app_main(void)
{
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
