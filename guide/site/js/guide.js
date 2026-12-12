// SPDX-License-Identifier: GPL-3.0-or-later
// The NamiReel guide's only script. Everything reads without it; it adds three things:
//   - a tapped screen picture opens large over the page (without it, the link opens the picture);
//   - on a wide screen, one Brick stays in view beside the steps and follows the one being read;
//   - search, on search.html, over js/search-index.js.
(function () {
  "use strict";

  // --- the zoom ---
  var zoom = document.getElementById("zoom");
  function closeZoom() { zoom.hidden = true; zoom.querySelector("img").removeAttribute("src"); }
  if (zoom) {
    document.addEventListener("click", function (e) {
      var a = e.target.closest && e.target.closest("a.bk-zoom");
      if (!a) return;
      e.preventDefault();
      var img = zoom.querySelector("img");
      img.src = a.getAttribute("href");
      var step = a.closest(".step");
      var say = step ? step.querySelector(".do") : null;
      zoom.querySelector("p").textContent = say ? say.textContent : "";
      img.alt = say ? say.textContent : "The screen";
      zoom.hidden = false;
      zoom.querySelector("button").focus();
    });
    zoom.addEventListener("click", function (e) { if (e.target !== zoom.querySelector("img")) closeZoom(); });
    document.addEventListener("keydown", function (e) { if (e.key === "Escape" && !zoom.hidden) closeZoom(); });
  }

  // --- a map drawing wider than a phone starts centred; it scrolls sideways for the labels ---
  document.querySelectorAll(".map-fig").forEach(function (f) {
    if (f.scrollWidth > f.clientWidth) f.scrollLeft = (f.scrollWidth - f.clientWidth) / 2;
  });

  // --- the Brick that stays in view ---
  var stage = document.querySelector(".stage-fig");
  var steps = document.querySelectorAll(".recipes .step");
  if (stage && steps.length && "IntersectionObserver" in window) {
    var current = null;
    var show = function (step) {
      if (step === current) return;
      if (current) current.classList.remove("now");
      current = step;
      step.classList.add("now");
      var svg = step.querySelector("svg.brick");
      stage.innerHTML = "";
      if (svg) stage.appendChild(svg.cloneNode(true));
      var cap = document.querySelector(".stage-cap");
      var recipe = step.closest(".recipe");
      var n = Array.prototype.indexOf.call(step.parentNode.children, step) + 1;
      if (cap && recipe) cap.textContent = recipe.querySelector("h2").textContent + ", step " + n;
    };
    var io = new IntersectionObserver(function (entries) {
      entries.forEach(function (en) { if (en.isIntersecting) show(en.target); });
    }, { rootMargin: "-45% 0px -50% 0px" });
    steps.forEach(function (s) { io.observe(s); });
    show(steps[0]);
  }

  // --- search ---
  var results = document.getElementById("results");
  if (results && window.NR_INDEX) {
    var input = document.getElementById("q");
    var params = new URLSearchParams(location.search);
    var q0 = params.get("q") || "";
    input.value = q0;
    var norm = function (s) { return s.toLowerCase().replace(/[^a-z0-9+ ]+/g, " "); };
    var mark = function (text, words) {
      var out = text.replace(/[&<>]/g, function (c) { return { "&": "&amp;", "<": "&lt;", ">": "&gt;" }[c]; });
      words.forEach(function (w) {
        if (w.length < 2) return;
        out = out.replace(new RegExp("(" + w.replace(/[.*+?^${}()|[\]\\]/g, "\\$&") + ")", "ig"), "<mark>$1</mark>");
      });
      return out;
    };
    var run = function (q) {
      var words = norm(q).split(/\s+/).filter(function (w) { return w; });
      if (!words.length) { results.innerHTML = ""; return; }
      var hits = [];
      window.NR_INDEX.forEach(function (e) {
        var t = norm(e.t), k = norm(e.k), score = 0, all = true;
        words.forEach(function (w) {
          var inT = t.indexOf(w) >= 0, inK = k.indexOf(w) >= 0;
          if (!inT && !inK) all = false;
          score += (inT ? 5 : 0) + (inK ? 1 : 0) + (new RegExp("\\b" + w).test(t) ? 3 : 0);
        });
        if (all) hits.push([score + (e.g === "How do I" ? 2 : 0), e]);
      });
      hits.sort(function (a, b) { return b[0] - a[0]; });
      if (!hits.length) { results.innerHTML = "<p>Nothing for that. Try one word: loop, chord, export, undo.</p>"; return; }
      results.innerHTML = "<ol>" + hits.slice(0, 40).map(function (h) {
        var e = h[1];
        var snippet = e.k.length > 160 ? e.k.slice(0, 157) + "..." : e.k;
        return '<li><a href="' + e.u + '">' + mark(e.t, words) + '</a><span class="g">' + e.g + "</span><p>" + mark(snippet, words) + "</p></li>";
      }).join("") + "</ol>";
    };
    run(q0);
    input.addEventListener("input", function () { run(input.value); });
  }
})();
