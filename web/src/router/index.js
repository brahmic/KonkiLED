import HomeView from "../views/HomeView.vue";
import TestView from "../views/TestView.vue";
import ModeSettingsView from "../views/ModeSettingsView.vue";
import WifiSettingsView from "../views/WifiSettingsView.vue";

export const routes = [
    {
        path: "/",
        name: "home",
        component: HomeView,
    },
    {
        path: "/test",
        name: "test",
        component: TestView,
    },
    {
        path: "/mode/:mode/settings",
        name: "mode-settings",
        component: ModeSettingsView,
    },
    {
        path: "/wifi",
        name: "wifi",
        component: WifiSettingsView,
    },
];
