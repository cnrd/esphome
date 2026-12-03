import esphome.codegen as cg
from esphome.types import ConfigType
from tests.testing_helpers import ComponentManifestOverride


def override_manifest(manifest: ComponentManifestOverride) -> None:
    # Test the real hub and sensor with a fake frame transport in place of GPIO/timers.
    manifest.resources = [
        r for r in manifest.resources if r.resource != "opentherm.cpp"
    ]
    manifest.dependencies = [*manifest.dependencies, "sensor"]
    manifest.multi_conf = False
    manifest.config_schema = None

    async def to_code(config: ConfigType) -> None:
        cg.add_define("OPENTHERM_USE_SENSOR")
        cg.add_define(
            "OPENTHERM_SENSOR_LIST(F, sep)",
            cg.RawExpression("F(t_ret) sep F(t_dhw_set_sensor)"),
        )
        cg.add_define(
            "OPENTHERM_SENSOR_MESSAGE_HANDLERS(M, E, es, P, ms)",
            cg.RawExpression(
                "M(RETURN_WATER_TEMP) E(t_ret, f88) P ms M(DHW_SETPOINT) E(t_dhw_set_sensor, f88) P"
            ),
        )
        cg.add_define(
            "OPENTHERM_SETTING_LIST(F, sep)",
            cg.RawExpression("F(float, test_setpoint, 48)"),
        )
        cg.add_define(
            "OPENTHERM_SETTING_MESSAGE_HANDLERS(M, E, es, P, ms)",
            cg.RawExpression("M(DHW_SETPOINT) E(test_setpoint, f88) P"),
        )

    manifest.to_code = to_code
