// Install tabs (default from the user agent) and copy buttons.
// Without JS both commands are shown and the copy buttons stay hidden.
(function () {
  "use strict";
  document.documentElement.classList.add("js");

  var tabs = document.querySelectorAll(".tab");
  function select(os) {
    for (var i = 0; i < tabs.length; i++) {
      var t = tabs[i];
      var on = t.getAttribute("data-os") === os;
      t.setAttribute("aria-selected", on ? "true" : "false");
      t.tabIndex = on ? 0 : -1;
      document.getElementById(t.getAttribute("aria-controls")).hidden = !on;
    }
  }
  for (var i = 0; i < tabs.length; i++) {
    tabs[i].addEventListener("click", function () { select(this.getAttribute("data-os")); });
    tabs[i].addEventListener("keydown", function (e) {
      if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
        var next = this.getAttribute("data-os") === "unix" ? "win" : "unix";
        select(next);
        document.querySelector('.tab[data-os="' + next + '"]').focus();
      }
    });
  }
  // userAgentData.platform when available; the UA fallback must not match "Darwin".
  var uaPlatform = navigator.userAgentData && navigator.userAgentData.platform;
  select(/Windows/i.test(uaPlatform || navigator.userAgent) ? "win" : "unix");

  function fallbackCopy(text) {
    var ta = document.createElement("textarea");
    ta.value = text;
    ta.setAttribute("readonly", "");
    ta.style.position = "fixed";
    ta.style.opacity = "0";
    document.body.appendChild(ta);
    ta.select();
    var ok = false;
    try { ok = document.execCommand("copy"); } catch (e) { ok = false; }
    document.body.removeChild(ta);
    return ok ? Promise.resolve() : Promise.reject();
  }

  var buttons = document.querySelectorAll(".copy");
  for (var j = 0; j < buttons.length; j++) {
    var b = buttons[j];
    b.hidden = false;
    b.addEventListener("click", function () {
      var btn = this;
      var text = btn.parentNode.querySelector(".text").textContent;
      var p = navigator.clipboard && window.isSecureContext
        ? navigator.clipboard.writeText(text)
        : fallbackCopy(text);
      p.then(function () {
        btn.textContent = "Copied!";
        btn.classList.add("done");
      }, function () {
        // Clipboard blocked: select the command so the user can copy it by hand.
        var r = document.createRange();
        r.selectNodeContents(btn.parentNode.querySelector(".text"));
        var sel = window.getSelection();
        sel.removeAllRanges();
        sel.addRange(r);
        btn.textContent = "Selected";
      }).then(function () {
        clearTimeout(btn._t);
        btn._t = setTimeout(function () {
          btn.textContent = "Copy";
          btn.classList.remove("done");
        }, 1800);
      });
    });
  }
})();
