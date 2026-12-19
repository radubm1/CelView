// Auto-generated TMP macro: test
macros.add("test", [](Sheet& s) {
    s.set("C:1"_c, "44");
    s.set("C:2"_c, "23");
    s.set("C:3"_c, "11");
});

// Auto-generated TMP macro: calc_min
macros.add("calc_min", [](Sheet& s) {
    s.set("D:1"_c, "asasa");
    s.set("D:2"_c, "32323");
    s.set("D:3"_c, "2122");
    constexpr auto dst = "D:4"_c;
    s.set_raw(dst.col, dst.row, from("D:2"_c >> "D:3"_c).min(s));
});

// Auto-generated TMP macro: Count_my
macros.add("Count_my", [](Sheet& s) {
    s.set("E:1"_c, "eqwe");
    s.set("E:2"_c, "qweqw");
    s.set("E:3"_c, "weqwe");
    s.set("E:4"_c, "weqwe");
    constexpr auto dst = "E:5"_c;
    s.set_raw(dst.col, dst.row, static_cast<double>(from("E:1"_c >> "E:4"_c).count(s)));
    s.set("E:1"_c, "1");
    s.set("E:2"_c, "2");
    s.set("E:3"_c, "3");
    s.set("E:4"_c, "4");
});

// Auto-generated TMP macro: av_test
macros.add("av_test", [](Sheet& s) {
    s.set("A:13"_c, "22");
    s.set("A:14"_c, "11");
    s.set("A:15"_c, "23");
    constexpr auto dst = "A:16"_c;
    s.set_raw(dst.col, dst.row, from("A:13"_c >> "A:15"_c).average(s));
});
// Auto-generated TMP macro: tst_cnt
macros.add("tst_cnt", [](Sheet& s) {
    s.set("A:11"_c, "12");
    s.set("A:12"_c, "11");
    s.set("A:13"_c, "43");
    s.set("A:14"_c, static_cast<double>(from("A:11"_c >> "A:14"_c).count(s)));
    s.set("A:14"_c, static_cast<double>(from("A:11"_c >> "A:13"_c).count(s)));
});

// Auto-generated TMP macro: tst_mid
macros.add("tst_mid", [](Sheet& s) {
    s.set("D:17"_c, "=REGEXEXTRACT(E15, \"^.{0,0}(.{0,2})\")");
});

