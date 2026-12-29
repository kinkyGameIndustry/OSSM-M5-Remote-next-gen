//EN
// Texts of the UI (src/ui/ui.c uses these names; SquareLine Studio does not).
// Names follow the OSSM's live viewer: Depth, Stroke, Speed, and the fourth
// value named per pattern (see sensation.h).
#define T_HEADER            "OSSM Remote"
#define T_BLANK             ""
#define T_MENU              "Menu"
#define T_DEMO              "Demo"
#define T_CONNECT           "Connect"
#define T_SETTINGS          "Settings"
#define T_MOTD              "Welcome to OSSM M5 Remote"
#define T_BATT              "Battery"
#define T_CREAMPIE          "Pullout"
#define T_START             "Start/Stop"
#define T_HOME              "Home"
#define T_SPEED             "Speed:"
#define T_DEPTH             "Depth:"
#define T_STROKE            "Stroke:"
// With OSSM-Stroke; with ossm-rs the pattern's own name (sensation.h)
#define T_SENSATION         "Sensation:"
// OSSM-Stroke only: hidden with ossm-rs (ui_ossm.cpp)
#define T_SETUP_DEPTH_I     "Set Depth Interactively"
#define T_SETUP_DEPTH_F     "Set Depth Fancy"
#define T_SELECT_PATTERN    "Select Pattern"
#define T_PATTERN_Button    "Select Pattern\nhold: Menu"
// OSSM-Stroke only: hidden with ossm-rs (ui_ossm.cpp)
#define T_SETUP_TORQUE      "Setup Torque"
#define T_OUT_TORQUE        "Outward Torque:"
#define T_IN_TORQUE         "Inward Torque:"
#define T_EJECT_SETTINGS    "EJECT Settings"
#define T_EJECT             "EJECT"
#define T_SAVE              "Save"
#define T_LOW               "Low"
#define T_HIGH              "High"
#define T_DARKM             "Dark Mode"
#define T_VIBRATE           "Vibrate"
#define T_TOUCHSETTING      "Touch Disabled"
#define T_HOMEWIFI          "WiFi"
#define T_WIFISETUP         "Setup"
#define T_WIFISETUP_FIRST   "WiFi setup"
#define T_UPDATE            "Update"
#define T_UPDATE_CHECK      "Check for update"
#define T_UPDATE_INSTALL    "Install"
// ossm-rs's patterns in its order (pattern-engine AnyPattern::all_builtin),
// selected by index. Used until the OSSM sent its own list (see ossm_link.h).
#define T_PATTERN_OPTIONS   "Simple Stroke\nDeeper\nHalf'n'Half\nHammerjack\nHumanize\nInsist\nJackhammer\nKnot\n" \
                            "Pull\nPush\nRobo Stroke\nStop'n'Go\nStutter\nTeasing Pounding\nNone\nRandom\nEcho\n" \
                            "Black Hole\nTeleport\nPinball\nHeartbeat"

// OSSM-Stroke's patterns, selected by index with CMD_PATTERN (as in 2.2.0)
#define T_PATTERN_OPTIONS_STROKE "SimpleStroke\nTeasingPounding\nRoboStroke\nHalfnHalf\nDeeper\nStopNGo\nInsist\nKnot"

#define T_Patterns          "Pattern:"
