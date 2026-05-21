# window.ms  —  MelonScript GUI demo
# Run with:  run /system/MelonScript/window.ms

# ── colours ──────────────────────────────────────────────────────────────
C_BG     = gui_color(20,  18,  40)
C_PANEL  = gui_color(35,  30,  70)
C_TITLE  = gui_color(100, 180, 255)
C_TEXT   = gui_color(200, 200, 220)
C_DIM    = gui_color(100, 100, 130)
C_BTN1   = gui_color(50,  110, 200)
C_BTN2   = gui_color(160, 60,  60)
C_BTN3   = gui_color(40,  140, 80)
C_OK     = gui_color(80,  220, 120)
C_RED    = gui_color(255, 80,  80)

# ── open window ───────────────────────────────────────────────────────────
w = gui_window("MelonScript GUI Demo", 360, 260)
if w < 0 then
  print("Failed to open window")
  exit()
end

fn draw_main()
  gui_clear(w)
  gui_fill(w, C_BG)

  # top panel stripe
  gui_rect(w, 0, 0, 360, 36, C_PANEL)
  gui_label(w, "MelonScript Window Demo", 10, 10, C_TITLE)

  # info text
  gui_label(w, "Click a button or press a key.", 10, 52, C_TEXT)
  gui_label(w, "Press Esc or click X to quit.",  10, 68, C_DIM)

  # separator line
  gui_line(w, 0, 85, 360, C_PANEL)

  # three buttons
  gui_button(w, "Say Hello",   20,  100, 100, 28, C_BTN1)
  gui_button(w, "Count to 5", 130, 100, 100, 28, C_BTN2)
  gui_button(w, "Draw Rects", 240, 100, 100, 28, C_BTN3)

  # bottom dim hint
  gui_label(w, "Ctrl+C cancels at any time", 10, 230, C_DIM)

  gui_repaint(w)
end

fn draw_hello()
  gui_clear(w)
  gui_fill(w, C_BG)
  gui_rect(w, 0, 0, 360, 36, C_PANEL)
  gui_label(w, "MelonScript Window Demo", 10, 10, C_TITLE)
  gui_label(w, "Hello from MelonScript!", 80, 110, C_OK)
  gui_label(w, "Click anywhere or press a key", 60, 135, C_DIM)
  gui_repaint(w)
end

fn draw_count(n)
  gui_clear(w)
  gui_fill(w, C_BG)
  gui_rect(w, 0, 0, 360, 36, C_PANEL)
  gui_label(w, "MelonScript Window Demo", 10, 10, C_TITLE)
  gui_label(w, "Counting...", 130, 80, C_TEXT)
  msg = "  " + str(n) + "  "
  gui_label(w, msg, 160, 115, C_OK)
  gui_repaint(w)
end

fn draw_rects()
  gui_clear(w)
  gui_fill(w, C_BG)
  gui_rect(w, 0, 0, 360, 36, C_PANEL)
  gui_label(w, "MelonScript Window Demo", 10, 10, C_TITLE)
  gui_label(w, "Coloured rectangles!", 110, 50, C_TEXT)
  gui_rect(w, 20,  70,  70, 50, gui_color(200, 60,  60))
  gui_rect(w, 100, 70,  70, 50, gui_color(60,  200, 60))
  gui_rect(w, 180, 70,  70, 50, gui_color(60,  60,  200))
  gui_rect(w, 260, 70,  70, 50, gui_color(200, 200, 60))
  gui_rect(w, 20,  130, 70, 50, gui_color(200, 60,  200))
  gui_rect(w, 100, 130, 70, 50, gui_color(60,  200, 200))
  gui_rect(w, 180, 130, 70, 50, gui_color(200, 130, 60))
  gui_rect(w, 260, 130, 70, 50, gui_color(130, 60,  200))
  gui_label(w, "Click or key to go back", 100, 200, C_DIM)
  gui_repaint(w)
end

# ── main loop ─────────────────────────────────────────────────────────────
draw_main()
running = true

while running do
  pos = gui_waitclick(w)

  # nil = Escape or Ctrl+C
  if type(pos) != "array" then
    running = false
  else
    cx = pos[0]
    cy = pos[1]

    # which button was clicked? (content-area coords)
    if cy >= 100 and cy <= 128 then
      if cx >= 20 and cx <= 120 then
        # Say Hello
        draw_hello()
        gui_waitkey()
        draw_main()
      elif cx >= 130 and cx <= 230 then
        # Count to 5
        i = 1
        while i <= 5 do
          draw_count(i)
          i = i + 1
        end
        draw_main()
      elif cx >= 240 and cx <= 340 then
        # Draw Rects
        draw_rects()
        gui_waitkey()
        draw_main()
      end
    end
  end
end

gui_close(w)
print("Window closed.")
