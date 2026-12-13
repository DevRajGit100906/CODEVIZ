#include "cvdb/stl_decoders.hpp"
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <tuple>
#include "cvdb/variables.hpp"
namespace cvdb {
StdKind std_kind(const std::string &b) {
    if (b == "std::__cxx11::basic_string" || b == "std::basic_string") return StdKind::String;
    if (b == "std::vector" || b == "std::__debug::vector") return StdKind::Vector;
    if (b == "std::map" || b == "std::multimap") return StdKind::Map;
    if (b == "std::set" || b == "std::multiset") return StdKind::Set;
    if (b == "std::unordered_map" || b == "std::unordered_multimap") return StdKind::Unordered;
    if (b == "std::unordered_set" || b == "std::unordered_multiset") return StdKind::UnorderedSet;
    if (b == "std::deque") return StdKind::Deque;
    if (b == "std::__cxx11::list" || b == "std::list") return StdKind::List;
    if (b == "std::forward_list") return StdKind::ForwardList;
    if (b == "std::stack" || b == "std::queue" || b == "std::priority_queue") return StdKind::Adaptor;
    if (b == "std::array") return StdKind::Array;
    if (b == "std::tuple") return StdKind::Tuple;
    if (b == "std::unique_ptr") return StdKind::UniquePtr;
    if (b == "std::shared_ptr" || b == "std::weak_ptr") return StdKind::SharedPtr;
    if (b == "std::optional") return StdKind::Optional;
    if (b == "__gnu_cxx::__normal_iterator") return StdKind::VectorIter;
    if (b == "std::_Rb_tree_iterator" || b == "std::_Rb_tree_const_iterator") return StdKind::TreeIter;
    if (b == "std::_List_iterator" || b == "std::_List_const_iterator") return StdKind::ListIter;
    if (b == "std::__detail::_Node_iterator" || b == "std::__detail::_Node_const_iterator") return StdKind::HashIter;
    if (b == "std::_Deque_iterator") return StdKind::DequeIter;
    if (b == "std::bitset") return StdKind::Bitset;
    if (b == "std::pair") return StdKind::Pair;
    return StdKind::None;
}
namespace {
const char *ELLIPSIS = "\xe2\x80\xa6";
constexpr int64_t BIG = int64_t(1) << 40;
struct Bad {};
uint64_t round_up(uint64_t v, uint64_t a) { return a ? (v + a - 1) / a * a : v; }
}
bool Renderer::std_value(uint64_t addr, int s, const std::string &ty, int depth, int &out) {
    StdKind kind = std_kind(T.template_base(s));
    if (kind == StdKind::Pair) return false;
    Memory &M = c_.mem;
    auto F = [&](int t, const char *name, uint64_t &off, int &ft) {
        if (!T.find_field(t, name, off, ft)) throw Bad();
    };
    auto rd = [&](uint64_t a) { return M.u64(a); };
    struct Seq {
        std::vector<int> e;
        std::vector<std::pair<int, int>> kv;
        int64_t total = -1;
        int64_t cap = -1;
    };
    auto child = [&](uint64_t a, int t) { return value(a, t, depth + 1); };
    auto emit = [&](const char *k, const Seq &q, bool with_cap) {
        bool is_map = std::string(k) == "map";
        size_t got = is_map ? q.kv.size() : q.e.size();
        bool trunc = q.total >= 0 && int64_t(got) < q.total;
        std::string list = "[";
        if (is_map)
            for (size_t i = 0; i < q.kv.size(); ++i) list += (i ? ",[" : "[") + std::to_string(q.kv[i].first) + "," + std::to_string(q.kv[i].second) + "]";
        else
            for (size_t i = 0; i < q.e.size(); ++i) list += (i ? "," : "") + std::to_string(q.e[i]);
        if (trunc) list += std::string(got ? "," : "") + json_str(ELLIPSIS);
        list += "]";
        std::string body = std::string("\"k\":\"") + k + "\",\"ty\":" + json_str(ty) + (is_map ? ",\"kv\":" : ",\"e\":") + list;
        if (with_cap && q.cap >= 0) body += ",\"cap\":" + std::to_string(q.cap);
        if (trunc) body += ",\"trunc\":{\"shown\":" + std::to_string(got) + ",\"total\":" + std::to_string(q.total) + "}";
        return c_.I.val(body);
    };
    auto tuple_elems = [&](int t, uint64_t a) {
        std::vector<std::tuple<int64_t, uint64_t, int>> els;
        std::function<void(int, uint64_t, int)> walk = [&](int tt, uint64_t aa, int guard) {
            if (guard > 64) return;
            int st = T.strip(tt);
            const Type ty2 = T.at(st);
            for (auto &f : ty2.fields) {
                if (!f.base) continue;
                int bs = T.strip(f.type);
                const std::string &bn = T.at(bs).name;
                if (bn.rfind("std::_Head_base<", 0) == 0) {
                    int64_t idx = std::strtoll(bn.c_str() + 16, nullptr, 10);
                    uint64_t oh;
                    int th;
                    if (T.find_field(bs, "_M_head_impl", oh, th)) els.emplace_back(idx, aa + f.offset + oh, th);
                    else {
                        int head = T.tparam(bs, "_Head");
                        els.emplace_back(idx, aa + f.offset, head >= 0 ? head : bs);
                    }
                } else if (bn.rfind("std::_Tuple_impl<", 0) == 0) walk(bs, aa + f.offset, guard + 1);
            }
        };
        walk(t, a, 0);
        std::sort(els.begin(), els.end(), [](const auto &x, const auto &y) { return std::get<0>(x) < std::get<0>(y); });
        return els;
    };
    std::function<bool(uint64_t, int, Seq &)> seq_of = [&](uint64_t a, int t, Seq &q) -> bool {
        t = T.strip(t);
        StdKind k = std_kind(T.template_base(t));
        if (k == StdKind::Vector) {
            int elem = T.tparam(t, "_Tp");
            if (elem < 0) throw Bad();
            uint64_t oi, os, of, oe;
            int ti, ts, tf, te;
            F(t, "_M_impl", oi, ti);
            F(ti, "_M_start", os, ts);
            F(ti, "_M_finish", of, tf);
            F(ti, "_M_end_of_storage", oe, te);
            int es = T.strip(elem);
            if (T.at(es).kind == TK::Base && T.at(es).enc == dw::ATE_boolean) {
                uint64_t op, oo;
                int tp, to;
                F(ts, "_M_p", op, tp);
                F(ts, "_M_offset", oo, to);
                uint64_t sp = rd(a + oi + os + op), fp = rd(a + oi + of + op), ep = rd(a + oi + oe);
                uint32_t so = uint32_t(rd(a + oi + os + oo)), fo = uint32_t(rd(a + oi + of + oo));
                if (fp < sp || ep < sp) return false;
                int64_t len = int64_t((fp - sp) / 8) * 64 + fo;
                if (len < 0 || len >= BIG) return false;
                q.total = len;
                q.cap = int64_t((ep - sp) / 8) * 64;
                int64_t shown = take(len);
                uint64_t p = sp;
                uint32_t bit = so;
                for (int64_t i = 0; i < shown; ++i) {
                    uint64_t w = rd(p);
                    bool v = (w >> bit) & 1;
                    q.e.push_back(c_.I.val(std::string("\"k\":\"bool\",\"ty\":\"bool\",\"r\":\"") + (v ? "true" : "false") + "\""));
                    if (++bit == 64) {
                        bit = 0;
                        p += 8;
                    }
                }
                return true;
            }
            uint64_t esz = T.size(elem);
            if (esz == 0) return false;
            uint64_t sp = rd(a + oi + os), fp = rd(a + oi + of), ep = rd(a + oi + oe);
            if (fp < sp || (fp - sp) % esz) return false;
            int64_t total = int64_t((fp - sp) / esz);
            if (total >= BIG) return false;
            q.total = total;
            q.cap = ep >= sp ? int64_t((ep - sp) / esz) : -1;
            int64_t shown = take(total);
            for (int64_t i = 0; i < shown; ++i) q.e.push_back(child(sp + uint64_t(i) * esz, elem));
            return true;
        }
        if (k == StdKind::Deque) {
            int elem = T.tparam(t, "_Tp");
            if (elem < 0) throw Bad();
            uint64_t oi, os, of, oc, ofi, ol, on;
            int ti, ts, tf, tc, tfi, tl, tn;
            F(t, "_M_impl", oi, ti);
            F(ti, "_M_start", os, ts);
            F(ti, "_M_finish", of, tf);
            F(ts, "_M_cur", oc, tc);
            F(ts, "_M_first", ofi, tfi);
            F(ts, "_M_last", ol, tl);
            F(ts, "_M_node", on, tn);
            uint64_t esz = T.size(elem);
            if (esz == 0) return false;
            uint64_t bufsize = esz < 512 ? 512 / esz : 1;
            uint64_t s0 = a + oi + os, f0 = a + oi + of;
            uint64_t scur = rd(s0 + oc), slast = rd(s0 + ol), snode = rd(s0 + on);
            uint64_t fcur = rd(f0 + oc), ffirst = rd(f0 + ofi), fnode = rd(f0 + on);
            int64_t dn = (int64_t(fnode) - int64_t(snode)) / 8 - 1;
            int64_t ds = (int64_t(slast) - int64_t(scur)) / int64_t(esz);
            int64_t de = (int64_t(fcur) - int64_t(ffirst)) / int64_t(esz);
            int64_t size = int64_t(bufsize) * dn + ds + de;
            if (size < 0 || size >= BIG) return false;
            q.total = size;
            int64_t shown = take(size);
            uint64_t p = scur, end = slast, node = snode;
            for (int64_t i = 0; i < shown && p != fcur; ++i) {
                q.e.push_back(child(p, elem));
                p += esz;
                if (p == end) {
                    node += 8;
                    p = rd(node);
                    end = p + bufsize * esz;
                }
            }
            return true;
        }
        if (k == StdKind::List || k == StdKind::ForwardList) {
            int elem = T.tparam(t, "_Tp");
            if (elem < 0) throw Bad();
            uint64_t oi, oh, onx;
            int ti, th, tnx;
            F(t, "_M_impl", oi, ti);
            if (k == StdKind::List) F(ti, "_M_node", oh, th);
            else F(ti, "_M_head", oh, th);
            F(th, "_M_next", onx, tnx);
            uint64_t header = a + oi + oh;
            uint64_t so = round_up(k == StdKind::List ? 16 : 8, T.align(elem));
            int64_t shown = take(c_.lim.array_elems);
            uint64_t node = rd(header + onx);
            for (int64_t i = 0; i < shown && node != header && node != 0; ++i) {
                q.e.push_back(child(node + so, elem));
                node = rd(node + onx);
            }
            return true;
        }
        if (k == StdKind::Array) {
            int elem = T.tparam(t, "_Tp");
            int64_t n = 0;
            if (elem < 0 || !T.vparam(t, "_Nm", n)) throw Bad();
            uint64_t oe;
            int te;
            F(t, "_M_elems", oe, te);
            uint64_t esz = T.size(elem);
            q.total = n;
            int64_t shown = take(n);
            for (int64_t i = 0; i < shown; ++i) q.e.push_back(child(a + oe + uint64_t(i) * esz, elem));
            return true;
        }
        if (k == StdKind::Adaptor) {
            uint64_t oc;
            int tc;
            F(t, "c", oc, tc);
            return seq_of(a + oc, tc, q);
        }
        throw Bad();
    };
    try {
        switch (kind) {
        case StdKind::String: {
            int ch = T.tparam(s, "_CharT");
            if (ch >= 0 && T.size(ch) != 1) {
                out = opaque(ty, "{\xe2\x80\xa6}");
                return true;
            }
            uint64_t o1, o2, ol;
            int t1, t2, tl;
            F(s, "_M_dataplus", o1, t1);
            F(t1, "_M_p", o2, t2);
            F(s, "_M_string_length", ol, tl);
            uint64_t p = rd(addr + o1 + o2);
            int64_t len = int64_t(rd(addr + ol));
            if (len < 0 || len >= BIG) {
                out = opaque(ty, "?");
                return true;
            }
            int64_t cap = c_.lim.array_elems;
            int64_t n = std::min(len, cap);
            std::string text = n > 0 ? M.bytes(p, size_t(n)) : std::string();
            std::string body = "\"k\":\"str\",\"ty\":" + json_str(ty) + ",\"r\":" + json_str(utf8_sanitize(text)) + ",\"len\":" + std::to_string(len);
            if (len > cap) body += ",\"trunc\":{\"shown\":" + std::to_string(cap) + ",\"total\":" + std::to_string(len) + "}";
            out = c_.I.val(body);
            return true;
        }
        case StdKind::Vector: {
            Seq q;
            out = seq_of(addr, s, q) ? emit("vector", q, true) : opaque(ty, "?");
            return true;
        }
        case StdKind::Deque: case StdKind::List: case StdKind::ForwardList: case StdKind::Array: case StdKind::Adaptor: {
            Seq q;
            out = seq_of(addr, s, q) ? emit("seq", q, false) : opaque(ty, "?");
            return true;
        }
        case StdKind::Map: case StdKind::Set: {
            uint64_t ot, oi, oh, on, ol, orr, op;
            int tt, ti, th, tn, tl, tr, tp;
            F(s, "_M_t", ot, tt);
            int val = T.tparam(tt, "_Val");
            if (val < 0) throw Bad();
            F(tt, "_M_impl", oi, ti);
            F(ti, "_M_header", oh, th);
            F(ti, "_M_node_count", on, tn);
            F(th, "_M_left", ol, tl);
            F(th, "_M_right", orr, tr);
            F(th, "_M_parent", op, tp);
            uint64_t header = addr + ot + oi + oh;
            int64_t count = int64_t(rd(addr + ot + oi + on));
            if (count < 0 || count >= BIG) {
                out = opaque(ty, "?");
                return true;
            }
            uint64_t so = round_up(T.size(th), T.align(val));
            uint64_t ofi = 0, ose = 0;
            int tfi = -1, tse = -1;
            bool is_map = kind == StdKind::Map;
            if (is_map) {
                F(val, "first", ofi, tfi);
                F(val, "second", ose, tse);
            }
            Seq q;
            q.total = count;
            int64_t shown = take(count);
            uint64_t node = rd(header + ol);
            for (int64_t i = 0; i < shown; ++i) {
                if (node == 0 || node == header) break;
                if (is_map) {
                    int k1 = child(node + so + ofi, tfi);
                    int v1 = child(node + so + ose, tse);
                    q.kv.push_back({k1, v1});
                } else q.e.push_back(child(node + so, val));
                uint64_t r = rd(node + orr);
                if (r) {
                    node = r;
                    for (int g = 0; g < 128; ++g) {
                        uint64_t l = rd(node + ol);
                        if (!l) break;
                        node = l;
                    }
                } else {
                    uint64_t p = rd(node + op);
                    for (int g = 0; g < 128 && p && node == rd(p + orr); ++g) {
                        node = p;
                        p = rd(p + op);
                    }
                    if (rd(node + orr) != p) node = p;
                }
            }
            out = emit(is_map ? "map" : "set", q, false);
            return true;
        }
        case StdKind::Unordered: case StdKind::UnorderedSet: {
            uint64_t oh, ob, on, oc;
            int th, tb, tn, tc;
            F(s, "_M_h", oh, th);
            int val = T.tparam(th, "_Value");
            if (val < 0) throw Bad();
            F(th, "_M_before_begin", ob, tb);
            F(tb, "_M_nxt", on, tn);
            F(th, "_M_element_count", oc, tc);
            int64_t count = int64_t(rd(addr + oh + oc));
            if (count < 0 || count >= BIG) {
                out = opaque(ty, "?");
                return true;
            }
            uint64_t so = round_up(8, T.align(val));
            bool is_map = kind == StdKind::Unordered;
            uint64_t ofi = 0, ose = 0;
            int tfi = -1, tse = -1;
            if (is_map) {
                F(val, "first", ofi, tfi);
                F(val, "second", ose, tse);
            }
            Seq q;
            q.total = count;
            int64_t shown = take(count);
            uint64_t node = rd(addr + oh + ob + on);
            for (int64_t i = 0; i < shown && node; ++i) {
                if (is_map) {
                    int k1 = child(node + so + ofi, tfi);
                    int v1 = child(node + so + ose, tse);
                    q.kv.push_back({k1, v1});
                } else q.e.push_back(child(node + so, val));
                node = rd(node);
            }
            out = emit(is_map ? "map" : "set", q, false);
            return true;
        }
        case StdKind::Tuple: {
            auto els = tuple_elems(s, addr);
            Seq q;
            int64_t shown = take(c_.lim.array_elems);
            for (size_t i = 0; i < els.size() && int64_t(i) < shown; ++i) q.e.push_back(child(std::get<1>(els[i]), std::get<2>(els[i])));
            out = emit("seq", q, false);
            return true;
        }
        case StdKind::UniquePtr: {
            uint64_t o1, o2;
            int t1, t2;
            F(s, "_M_t", o1, t1);
            F(t1, "_M_t", o2, t2);
            auto els = tuple_elems(t2, addr + o1 + o2);
            if (els.empty()) throw Bad();
            int pt = T.strip(std::get<2>(els[0]));
            if (T.at(pt).kind != TK::Pointer) throw Bad();
            out = pointer_value(rd(std::get<1>(els[0])), pt, ty);
            return true;
        }
        case StdKind::SharedPtr: {
            uint64_t o;
            int t;
            F(s, "_M_ptr", o, t);
            int pt = T.strip(t);
            out = pointer_value(rd(addr + o), pt, ty);
            return true;
        }
        case StdKind::Optional: {
            uint64_t op, oe, os, ov;
            int tp, te, ts, tv;
            F(s, "_M_payload", op, tp);
            F(tp, "_M_engaged", oe, te);
            F(tp, "_M_payload", os, ts);
            F(ts, "_M_value", ov, tv);
            uint8_t engaged = 0;
            if (!M.read(addr + op + oe, &engaged, 1)) throw MemoryError("optional");
            Seq q;
            int64_t shown = take(c_.lim.array_elems);
            if (engaged && shown > 0) q.e.push_back(child(addr + op + os + ov, tv));
            out = emit("seq", q, false);
            return true;
        }
        case StdKind::VectorIter: {
            uint64_t oc;
            int tc;
            F(s, "_M_current", oc, tc);
            uint64_t p = rd(addr + oc);
            int target = T.at(T.strip(tc)).target;
            out = opaque(ty, p ? summary(p, target, 0) : "non-dereferenceable iterator for std::vector");
            return true;
        }
        case StdKind::TreeIter: {
            uint64_t on;
            int tn;
            F(s, "_M_node", on, tn);
            int val = T.tparam(s, "_Tp");
            uint64_t p = rd(addr + on);
            if (!p || val < 0) {
                out = opaque(ty, "non-dereferenceable iterator for associative container");
                return true;
            }
            uint32_t color = uint32_t(rd(p) & 0xffffffffu);
            uint64_t parent = rd(p + 8);
            bool header = (parent == 0 && rd(p + 16) == p) || (color == 0 && parent && rd(parent + 8) == p);
            out = opaque(ty, header ? "end()" : summary(p + round_up(32, T.align(val)), val, 0));
            return true;
        }
        case StdKind::ListIter: case StdKind::HashIter: case StdKind::DequeIter: {
            uint64_t on;
            int tn;
            F(s, kind == StdKind::ListIter ? "_M_node" : "_M_cur", on, tn);
            int val = T.tparam(s, kind == StdKind::HashIter ? "_Value" : "_Tp");
            uint64_t p = rd(addr + on);
            if (!p || val < 0) {
                out = opaque(ty, "non-dereferenceable iterator");
                return true;
            }
            uint64_t so = kind == StdKind::ListIter ? round_up(16, T.align(val)) : kind == StdKind::HashIter ? round_up(8, T.align(val)) : 0;
            out = opaque(ty, summary(p + so, val, 0));
            return true;
        }
        case StdKind::Bitset: {
            int64_t n = 0;
            if (!T.vparam(s, "_Nb", n) || n < 0) throw Bad();
            uint64_t ow;
            int tw;
            F(s, "_M_w", ow, tw);
            uint64_t words = std::max<uint64_t>(1, (uint64_t(n) + 63) / 64);
            std::string raw = M.bytes(addr + ow, size_t(words * 8));
            std::string bits;
            for (int64_t i = n - 1; i >= 0; --i) bits += ((uint8_t(raw[size_t(i / 8)]) >> (i % 8)) & 1) ? '1' : '0';
            int64_t cap = c_.lim.array_elems;
            std::string body = "\"k\":\"str\",\"ty\":" + json_str(ty) + ",\"r\":" + json_str(bits.substr(0, size_t(cap))) + ",\"len\":" + std::to_string(n);
            if (n > cap) body += ",\"trunc\":{\"shown\":" + std::to_string(cap) + ",\"total\":" + std::to_string(n) + "}";
            out = c_.I.val(body);
            return true;
        }
        default:
            out = opaque(ty, "{\xe2\x80\xa6}");
            return true;
        }
    } catch (const Bad &) {
        out = opaque(ty, "{\xe2\x80\xa6}");
        return true;
    } catch (const MemoryError &) {
        out = opaque(ty, "?");
        return true;
    }
}
}
