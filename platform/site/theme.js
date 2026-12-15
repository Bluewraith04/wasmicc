// Light/dark theme: the choice is kept in localStorage and shared by the docs and the playground.
// Pages set the starting theme with a one-line inline script in <head> so there is no flash.
(function () {
    var root = document.documentElement;
    function label(btn) {
        btn.setAttribute("aria-label", root.dataset.theme === "dark" ? "Switch to light theme" : "Switch to dark theme");
    }
    document.querySelectorAll("[data-theme-toggle]").forEach(function (btn) {
        label(btn);
        btn.addEventListener("click", function () {
            root.dataset.theme = root.dataset.theme === "dark" ? "light" : "dark";
            try { localStorage.setItem("wasmicc-theme", root.dataset.theme); } catch (e) { /* storage blocked */ }
            document.querySelectorAll("[data-theme-toggle]").forEach(label);
            document.dispatchEvent(new CustomEvent("wasmicc-theme", { detail: root.dataset.theme }));
        });
    });
})();
