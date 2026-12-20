"""CDC ACM EP0 state-machine host tests (host model of qcdwc3dev.c).

A pure-Python model mirroring the EP0 branches in
``kernel/qcdwc3dev.c`` -- ``dwc3dev_ep0_setup`` (setup dispatch),
``dwc3dev_ep0_complete`` (stage completion), ``dwc3dev_ep0_stall`` /
``dwc3dev_ep0_arm_setup`` (stall + rearm) and the ``phys <= 1``
XFERCOMPLETE dispatch in ``dwc3dev_poll_events``.  Descriptor bytes,
state/TRB/phys-endpoint constants are parsed out of the C source at
test time, so the expectations track the shipped driver bytes rather
than re-typed guesses (same technique as test_cdc_acm_desc.py).

Reference map (kernel/qcdwc3dev.c as read):
  states/TRB/phys defines ... lines 93-127, 143-149, 200-206
  descriptors ................ lines 208-256
  ep0_queue/arm_setup/stall .. lines 387-420
  get_string ................. lines 422-434
  ep0_setup .................. lines 436-542
  ep0_complete ............... lines 544-578
  poll dispatch + reset ...... lines 620-638
  default line coding ........ lines 735-739

QUIRK / AMBIGUITY flags (encoded C behaviour, flagged -- C not edited):
  Q1  Direction (bmRequestType bit7) is only enforced in the common
      DATA_IN tail (GET_DESCRIPTOR / GET_STATUS / GET_LINE_CODING).
      Early-return requests (SET_ADDRESS, SET_CONFIGURATION,
      SET_CONTROL_LINE_STATE, SET_LINE_CODING) ignore direction.
  Q2  Dispatch masks only ``reqtype & 0x60``; recipient bits are
      never validated, and the CDC branch only checks
      ``(windex & 0xff) == 0`` (wIndex high byte ignored, string
      language ID wIndex ignored entirely).
  Q3  SET_ADDRESS with wValue 0: pending becomes 0 and
      ep0_complete applies addresses only ``if pending != 0``, so a
      previously assigned address is *kept*, not cleared.  Also
      ``wvalue & 0x7f`` silently masks off bits above the 7-bit
      address, and wLength is ignored.
  Q4  SET_CONFIGURATION 0 clears sc_configured but never clears
      DWC3_DALEPENA bits nor disarms the bulk endpoints.  Any
      non-zero low byte of wValue configures, and re-configuring 1
      while already configured re-runs ep_config + re-arms bulk OUT
      (no already-configured guard).  Note the C comment at line 467
      says "phys 2 (out), 3 (in), 5 (notify in)" but the macros it
      uses are BULK_OUT=4, BULK_IN=5, NOTIFY_IN=3 -- tests follow
      the macros, not the comment.
  Q5  GET_STATUS ignores wValue/wIndex/recipient and always
      returns two zero bytes (truncated by wLength like any tail
      request).
  Q6  SET_LINE_CODING checks only ``wlength != 7``.  Its DATA_OUT
      completion memcpy()s 7 bytes from ep0buf into
      ``uint16_t sc_line_coding[7]`` without checking the actually
      transferred length (short-packet residual is not examined);
      the model stores the 7 wire bytes directly, which matches
      GET_LINE_CODING's ``memcpy(..., &sc_line_coding[0], 7)`` on a
      little-endian target (the C storage is uint16_t[7], so the
      wire view is endian-dependent in C, byte-exact in the model).
  Q7  Zero-length DATA_IN: a tail request with wLength 0 still
      queues a 0-byte CTRL_DATA TRB and transits DATA_IN ->
      STATUS_OUT instead of going straight to a status stage.
  Q8  dwc3dev_ep0_stall() sets EP0_STALL then immediately calls
      arm_setup(), so EP0_STALL is never the resting state after a
      stall; both endpoint stalls are set *and cleared* in-line.
  Q9  SET_CONTROL_LINE_STATE stores the full uint16_t wValue;
      only bits 0 (DTR) / 1 (RTS) are defined by CDC ACM.  wLength
      and direction are ignored (early return, see Q1).
  Q10 Bus reset/disconnect clears address+pending+configured but
      leaves line coding / control-line state untouched.
"""

import pathlib
import re
import struct
import unittest

SRC = pathlib.Path(__file__).resolve().parent.parent / "kernel" / "qcdwc3dev.c"
C_TEXT = SRC.read_text()


def extract_array(text, name):
    m = re.search(rf"{name}\[(\d+)\]\s*=\s*\{{(.*?)\}};", text, re.S)
    if not m:
        raise AssertionError(f"array {name} not found")
    vals = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+", m.group(2))]
    return bytes(vals), int(m.group(1))


def parse_define(text, name):
    m = re.search(rf"^#define\s+{name}\s+(0x[0-9a-fA-F]+|\d+)\b", text, re.M)
    if not m:
        raise AssertionError(f"#define {name} not found")
    return int(m.group(1), 0)


DESC_NAMES = [
    "dwc3_dev_desc", "dwc3_cfg_desc", "dwc3_str_lang", "dwc3_str_mfr",
    "dwc3_str_prod", "dwc3_str_ser", "dwc3_str_if0", "dwc3_str_if1",
    "dwc3_str_func",
]
DESCS = {}
DECL_SIZES = {}
for _name in DESC_NAMES:
    DESCS[_name], DECL_SIZES[_name] = extract_array(C_TEXT, _name)

# State / TRB / phys constants parsed from the C #defines.
EP0_SETUP = parse_define(C_TEXT, "EP0_SETUP")
EP0_DATA_IN = parse_define(C_TEXT, "EP0_DATA_IN")
EP0_DATA_OUT = parse_define(C_TEXT, "EP0_DATA_OUT")
EP0_STATUS_IN = parse_define(C_TEXT, "EP0_STATUS_IN")
EP0_STATUS_OUT = parse_define(C_TEXT, "EP0_STATUS_OUT")
EP0_STALL = parse_define(C_TEXT, "EP0_STALL")

TRB_SETUP = parse_define(C_TEXT, "DWC3_TRBCTL_CTRL_SETUP")
TRB_STATUS2 = parse_define(C_TEXT, "DWC3_TRBCTL_CTRL_STATUS2")
TRB_STATUS3 = parse_define(C_TEXT, "DWC3_TRBCTL_CTRL_STATUS3")
TRB_DATA = parse_define(C_TEXT, "DWC3_TRBCTL_CTRL_DATA")
TRB_NORMAL = parse_define(C_TEXT, "DWC3_TRBCTL_NORMAL")

CMD_SETSTALL = parse_define(C_TEXT, "DWC3_CMD_SETSTALL")
CMD_CLEARSTALL = parse_define(C_TEXT, "DWC3_CMD_CLEARSTALL")

PHYS_EP0_OUT = parse_define(C_TEXT, "DWC3_PHYS_EP0_OUT")
PHYS_EP0_IN = parse_define(C_TEXT, "DWC3_PHYS_EP0_IN")
PHYS_BULK_OUT = parse_define(C_TEXT, "DWC3_PHYS_BULK_OUT")
PHYS_BULK_IN = parse_define(C_TEXT, "DWC3_PHYS_BULK_IN")
PHYS_NOTIFY_IN = parse_define(C_TEXT, "DWC3_PHYS_NOTIFY_IN")

# dwc3dev_get_string() index map (C lines 422-434).
STRINGS = {
    0: DESCS["dwc3_str_lang"], 1: DESCS["dwc3_str_mfr"],
    2: DESCS["dwc3_str_prod"], 3: DESCS["dwc3_str_ser"],
    4: DESCS["dwc3_str_if0"], 5: DESCS["dwc3_str_if1"],
    6: DESCS["dwc3_str_func"],
}

# Default line coding from attach (C lines 735-739): uint16_t array
# [0]=0xc200, [1]=0x0001, [3]=8; first 7 bytes little-endian are
# baud 115200 (00 c2 01 00), stop-bits 0, parity 0, data-bits 8.
DEFAULT_LINE_CODING = struct.pack("<HHH", 0xC200, 0x0001, 0) + bytes([8])


def make_setup(reqtype, req, wvalue=0, windex=0, wlength=0):
    return struct.pack("<BBHHH", reqtype, req, wvalue, windex, wlength)


class EP0Model:
    """Python mirror of the dwc3dev softc EP0 fields + MMIO effects.

    Only effects observable in the C EP0 paths are modelled:
    sc_ep0_state, sc_setup/sc_ep0buf, sc_addr_pending + DCFG device
    address, sc_configured, sc_line_coding (as 7 wire bytes, Q6),
    sc_ctrl_line_state, queued TRBs, endpoint stall/config commands
    and DALEPENA bits.
    """

    def __init__(self):
        self.setup = bytearray(8)
        self.ep0buf = bytearray(512)
        self.addr_pending = 0
        self.dcfg_addr = 0          # DWC3_DCFG_DEVADDR field
        self.configured = 0
        self.line_coding = bytearray(DEFAULT_LINE_CODING)
        self.ctrl_line_state = 0
        self.dalepena = 0x3         # dwc3dev_reset_ep0: DALEPENA | 0x3
        self.queue_log = []         # (kind, trb_type, phys, len)
        self.ep_cmd_log = []        # (cmd, phys) stall/clearstall order
        self.ep_config_log = []     # (phys, type, mps, fifo)
        self.bulk_out_arms = []     # (phys, len, trb_type)
        self.state_history = []
        self.state = None
        self.arm_setup()

    # -- helpers mirroring C -------------------------------------
    def _set_state(self, state):
        self.state = state
        self.state_history.append(state)

    def arm_setup(self):
        # dwc3dev_ep0_arm_setup: ring[0] CTRL_SETUP TRB on EP0_OUT.
        self.queue_log.append(("setup", TRB_SETUP, PHYS_EP0_OUT, 8))
        self._set_state(EP0_SETUP)

    def stall(self):
        # dwc3dev_ep0_stall: SETSTALL OUT, IN; CLEARSTALL OUT, IN;
        # state=EP0_STALL; arm_setup()  -> resting state is SETUP (Q8).
        for cmd, phys in ((CMD_SETSTALL, PHYS_EP0_OUT),
                          (CMD_SETSTALL, PHYS_EP0_IN),
                          (CMD_CLEARSTALL, PHYS_EP0_OUT),
                          (CMD_CLEARSTALL, PHYS_EP0_IN)):
            self.ep_cmd_log.append((cmd, phys))
        self._set_state(EP0_STALL)
        self.arm_setup()

    def queue(self, trb_type, phys, length):
        # dwc3dev_ep0_queue: single TRB at ring[1].
        self.queue_log.append(("ep0", trb_type, phys, length))

    def ep_config(self, phys, eptype, mps, fifo):
        self.ep_config_log.append((phys, eptype, mps, fifo))

    @property
    def last_ep0_queue(self):
        ep0 = [q for q in self.queue_log if q[0] == "ep0"]
        return ep0[-1] if ep0 else None

    def ep0_queues(self):
        return [q for q in self.queue_log if q[0] == "ep0"]

    # -- dwc3dev_ep0_setup ---------------------------------------
    def ep0_setup(self):
        s = self.setup
        reqtype, req = s[0], s[1]
        wvalue = s[2] | (s[3] << 8)
        windex = s[4] | (s[5] << 8)
        wlength = s[6] | (s[7] << 8)
        buf = None
        buflen = 0
        expect_in = (reqtype & 0x80) != 0

        if (reqtype & 0x60) == 0x00:  # standard
            if req == 6:  # GET_DESCRIPTOR
                dtype = wvalue >> 8
                if dtype == 1:
                    buf, buflen = DESCS["dwc3_dev_desc"], len(DESCS["dwc3_dev_desc"])
                elif dtype == 2:
                    buf, buflen = DESCS["dwc3_cfg_desc"], len(DESCS["dwc3_cfg_desc"])
                elif dtype == 3:
                    b = STRINGS.get(wvalue & 0xFF)  # dwc3dev_get_string
                    if b is not None:
                        buf, buflen = b, len(b)
                # default: buf stays None -> stall in tail
            elif req == 5:  # SET_ADDRESS: apply after status (Q1,Q3)
                self.addr_pending = wvalue & 0x7F
                self._set_state(EP0_STATUS_IN)
                self.queue(TRB_STATUS3, PHYS_EP0_IN, 0)
                return
            elif req == 9:  # SET_CONFIGURATION (Q1,Q4)
                self.configured = 1 if (wvalue & 0xFF) != 0 else 0
                if self.configured:
                    self.ep_config(PHYS_BULK_OUT, 2, 512, 0)
                    self.ep_config(PHYS_BULK_IN, 2, 512, 2)
                    self.ep_config(PHYS_NOTIFY_IN, 3, 10, 1)
                    self.dalepena |= ((1 << PHYS_BULK_OUT) |
                                      (1 << PHYS_BULK_IN) |
                                      (1 << PHYS_NOTIFY_IN))
                    self.bulk_out_arms.append((PHYS_BULK_OUT, 512, TRB_NORMAL))
                self._set_state(EP0_STATUS_IN)
                self.queue(TRB_STATUS3, PHYS_EP0_IN, 0)
                return
            elif req == 0:  # GET_STATUS: 2 zero bytes (Q5)
                self.ep0buf[0] = 0
                self.ep0buf[1] = 0
                buf, buflen = bytes(self.ep0buf[:2]), 2
            # default: buf stays None -> stall in tail
        elif (reqtype & 0x60) == 0x20 and (windex & 0xFF) == 0:
            # CDC class, control interface 0 (Q2)
            if req == 0x20:  # SET_LINE_CODING: DATA OUT follows (Q1,Q6)
                if wlength != 7:
                    self.stall()
                    return
                self._set_state(EP0_DATA_OUT)
                self.queue(TRB_DATA, PHYS_EP0_OUT, wlength)
                return
            elif req == 0x21:  # GET_LINE_CODING
                self.ep0buf[:7] = self.line_coding[:7]
                buf, buflen = bytes(self.ep0buf[:7]), 7
            elif req == 0x22:  # SET_CONTROL_LINE_STATE: store (Q1,Q9)
                self.ctrl_line_state = wvalue
                self._set_state(EP0_STATUS_IN)
                self.queue(TRB_STATUS3, PHYS_EP0_IN, 0)
                return
            # default: buf stays None -> stall in tail

        # common tail (C lines 527-541)
        if buf is None:
            self.stall()
            return
        if not expect_in:
            self.stall()
            return
        if buflen > wlength:
            buflen = wlength
        self.ep0buf[:buflen] = buf[:buflen]
        self._set_state(EP0_DATA_IN)
        self.queue(TRB_DATA, PHYS_EP0_IN, buflen)

    # -- dwc3dev_ep0_complete ------------------------------------
    def complete(self, state=None):
        if state is None:
            state = self.state
        if state == EP0_DATA_IN:
            self._set_state(EP0_STATUS_OUT)
            self.queue(TRB_STATUS2, PHYS_EP0_OUT, 0)
        elif state == EP0_DATA_OUT:
            self.line_coding[:7] = self.ep0buf[:7]
            self._set_state(EP0_STATUS_IN)
            self.queue(TRB_STATUS3, PHYS_EP0_IN, 0)
        elif state == EP0_STATUS_IN:
            if self.addr_pending != 0:
                self.dcfg_addr = self.addr_pending
                self.addr_pending = 0
            self.arm_setup()
        elif state == EP0_STATUS_OUT:
            self.arm_setup()
        else:
            self.arm_setup()

    # -- dwc3dev_poll_events dispatch (phys<=1 XFERCOMPLETE) -----
    def xfer_complete(self, phys=PHYS_EP0_OUT):
        if phys > 1:
            return  # bulk-endpoint events are handled elsewhere in C
        if self.state == EP0_SETUP:
            self.ep0_setup()
        else:
            self.complete(self.state)

    def receive_setup(self, pkt):
        assert len(pkt) == 8
        self.setup = bytearray(pkt)
        self.xfer_complete(PHYS_EP0_OUT)

    def receive_data_out(self, data):
        # Host DATA_OUT stage lands in ep0buf, then XFERCOMPLETE fires.
        self.ep0buf[:len(data)] = data
        self.xfer_complete(PHYS_EP0_OUT)

    def bus_reset(self):
        # poll_events RESET/DISCONNECT branch (Q10).
        self.dcfg_addr = 0
        self.addr_pending = 0
        self.configured = 0
        self.arm_setup()


def get_desc_setup(dtype, index=0, wlength=0, reqtype=0x80, windex=0):
    return make_setup(reqtype, 6, (dtype << 8) | index, windex, wlength)


class EP0TestCase(unittest.TestCase):
    def setUp(self):
        self.m = EP0Model()

    def finish_data_in(self):
        self.m.xfer_complete(PHYS_EP0_IN)   # -> STATUS_OUT / STATUS2
        self.m.xfer_complete(PHYS_EP0_OUT)  # -> SETUP re-armed

    def assert_stalled_rearmed(self, queues_before=0):
        m = self.m
        self.assertEqual(m.state, EP0_SETUP)
        self.assertIn(EP0_STALL, m.state_history)
        self.assertEqual(m.ep_cmd_log[-4:], [
            (CMD_SETSTALL, PHYS_EP0_OUT), (CMD_SETSTALL, PHYS_EP0_IN),
            (CMD_CLEARSTALL, PHYS_EP0_OUT), (CMD_CLEARSTALL, PHYS_EP0_IN)])
        self.assertEqual(m.queue_log[-1],
                         ("setup", TRB_SETUP, PHYS_EP0_OUT, 8))
        self.assertEqual(len(m.ep0_queues()), queues_before)


class TestAnchoredToC(unittest.TestCase):
    """Model constants/descriptors must come from the C source."""

    def test_descriptor_lengths_match_declared_sizes(self):
        for name in DESC_NAMES:
            with self.subTest(name=name):
                self.assertEqual(len(DESCS[name]), DECL_SIZES[name])

    def test_state_and_trb_constants(self):
        self.assertEqual(
            [EP0_SETUP, EP0_DATA_IN, EP0_DATA_OUT, EP0_STATUS_IN,
             EP0_STATUS_OUT, EP0_STALL], [0, 1, 2, 3, 4, 5])
        self.assertEqual([TRB_SETUP, TRB_STATUS2, TRB_STATUS3, TRB_DATA],
                         [2, 3, 4, 5])

    def test_phys_endpoint_macros(self):
        # Macros (not the contradictory line-467 comment, Q4).
        self.assertEqual(
            [PHYS_EP0_OUT, PHYS_EP0_IN, PHYS_BULK_OUT, PHYS_BULK_IN,
             PHYS_NOTIFY_IN], [0, 1, 4, 5, 3])

    def test_c_source_anchors(self):
        for frag in [
            "if (wlength != 7)",
            "sc->sc_addr_pending = wvalue & 0x7f",
            "sc->sc_configured = (wvalue & 0xff) != 0",
            "if (buflen > wlength)",
            "(windex & 0xff) == 0",
            "memcpy(&sc->sc_line_coding[0], sc->sc_ep0buf.va, 7)",
            "DWC3_PHYS_BULK_OUT, 2, 512, 0",
            "DWC3_PHYS_BULK_IN, 2, 512, 2",
            "DWC3_PHYS_NOTIFY_IN, 3, 10, 1",
            "if (sc->sc_addr_pending != 0)",
        ]:
            with self.subTest(frag=frag):
                self.assertIn(frag, C_TEXT)


class TestGetDescriptor(EP0TestCase):
    def test_device_full_and_overlong_wlength(self):
        for wlen in (18, 64, 255):
            with self.subTest(wlength=wlen):
                self.setUp()
                self.m.receive_setup(get_desc_setup(1, wlength=wlen))
                self.assertEqual(self.m.state, EP0_DATA_IN)
                self.assertEqual(self.m.last_ep0_queue,
                                 ("ep0", TRB_DATA, PHYS_EP0_IN, 18))
                self.assertEqual(bytes(self.m.ep0buf[:18]),
                                 DESCS["dwc3_dev_desc"])

    def test_device_truncation_to_wlength(self):
        for wlen in (1, 8, 9):
            with self.subTest(wlength=wlen):
                self.setUp()
                self.m.receive_setup(get_desc_setup(1, wlength=wlen))
                self.assertEqual(self.m.last_ep0_queue,
                                 ("ep0", TRB_DATA, PHYS_EP0_IN, wlen))
                self.assertEqual(bytes(self.m.ep0buf[:wlen]),
                                 DESCS["dwc3_dev_desc"][:wlen])

    def test_zero_wlength_still_data_in_quirk_q7(self):
        self.m.receive_setup(get_desc_setup(1, wlength=0))
        self.assertEqual(self.m.state, EP0_DATA_IN)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_DATA, PHYS_EP0_IN, 0))

    def test_config_full_overlong_and_truncation(self):
        cfg = DESCS["dwc3_cfg_desc"]
        self.assertEqual(len(cfg), 75)
        for wlen, expect in ((75, 75), (255, 75), (9, 9), (2, 2)):
            with self.subTest(wlength=wlen):
                self.setUp()
                self.m.receive_setup(get_desc_setup(2, wlength=wlen))
                n = min(expect, wlen)
                self.assertEqual(self.m.last_ep0_queue,
                                 ("ep0", TRB_DATA, PHYS_EP0_IN, n))
                self.assertEqual(bytes(self.m.ep0buf[:n]), cfg[:n])

    def test_all_string_indices(self):
        for idx, blob in STRINGS.items():
            with self.subTest(idx=idx):
                self.setUp()
                self.m.receive_setup(
                    get_desc_setup(3, idx, wlength=0xFF, windex=0x0409))
                self.assertEqual(self.m.state, EP0_DATA_IN)
                self.assertEqual(self.m.last_ep0_queue,
                                 ("ep0", TRB_DATA, PHYS_EP0_IN, len(blob)))
                self.assertEqual(bytes(self.m.ep0buf[:len(blob)]), blob)

    def test_string_truncation(self):
        self.m.receive_setup(get_desc_setup(3, 1, wlength=10))
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_DATA, PHYS_EP0_IN, 10))
        self.assertEqual(bytes(self.m.ep0buf[:10]),
                         DESCS["dwc3_str_mfr"][:10])

    def test_unknown_string_index_stalls(self):
        for idx in (7, 0xFF):
            with self.subTest(idx=idx):
                self.setUp()
                self.m.receive_setup(get_desc_setup(3, idx, wlength=64))
                self.assert_stalled_rearmed()

    def test_unknown_descriptor_type_stalls(self):
        # Includes type 4 (device qualifier) etc.: C falls through
        # with buf==NULL -> stall.
        for dtype in (0, 4, 5, 0xFF):
            with self.subTest(dtype=dtype):
                self.setUp()
                self.m.receive_setup(get_desc_setup(dtype, wlength=64))
                self.assert_stalled_rearmed()

    def test_device_descriptor_ignores_windex_quirk_q2(self):
        self.m.receive_setup(get_desc_setup(1, wlength=18, windex=0x0409))
        self.assertEqual(self.m.state, EP0_DATA_IN)
        self.assertEqual(bytes(self.m.ep0buf[:18]),
                         DESCS["dwc3_dev_desc"])

    def test_string_ignores_language_id_quirk_q2(self):
        # German LANGID still returns the (only) English string 1.
        self.m.receive_setup(get_desc_setup(3, 1, wlength=30, windex=0x0807))
        self.assertEqual(bytes(self.m.ep0buf[:30]),
                         DESCS["dwc3_str_mfr"])

    def test_data_in_completion_sequence(self):
        self.m.receive_setup(get_desc_setup(1, wlength=18))
        self.assertEqual(self.m.state, EP0_DATA_IN)
        self.m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(self.m.state, EP0_STATUS_OUT)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_STATUS2, PHYS_EP0_OUT, 0))
        self.m.xfer_complete(PHYS_EP0_OUT)
        self.assertEqual(self.m.state, EP0_SETUP)
        self.assertEqual(self.m.queue_log[-1],
                         ("setup", TRB_SETUP, PHYS_EP0_OUT, 8))


class TestSetAddress(EP0TestCase):
    def _set_address(self, addr, reqtype=0x00, wlength=0):
        self.m.receive_setup(make_setup(reqtype, 5, addr, 0, wlength))

    def test_deferred_apply_until_status_complete(self):
        self._set_address(5)
        # Status stage queued, but hardware address still 0 (C
        # applies sc_addr_pending only in EP0_STATUS_IN completion).
        self.assertEqual(self.m.addr_pending, 5)
        self.assertEqual(self.m.dcfg_addr, 0)
        self.assertEqual(self.m.state, EP0_STATUS_IN)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_STATUS3, PHYS_EP0_IN, 0))
        self.m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(self.m.dcfg_addr, 5)
        self.assertEqual(self.m.addr_pending, 0)
        self.assertEqual(self.m.state, EP0_SETUP)

    def test_address_masked_to_7_bits_quirk_q3(self):
        self._set_address(0x85)
        self.assertEqual(self.m.addr_pending, 5)

    def test_zero_address_keeps_previous_quirk_q3(self):
        self._set_address(5)
        self.m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(self.m.dcfg_addr, 5)
        self._set_address(0)
        self.assertEqual(self.m.addr_pending, 0)
        self.assertEqual(self.m.state, EP0_STATUS_IN)
        self.m.xfer_complete(PHYS_EP0_IN)
        # C: `if (sc_addr_pending != 0)` -- 0 never written to DCFG.
        self.assertEqual(self.m.dcfg_addr, 5)

    def test_wrong_direction_accepted_quirk_q1(self):
        self._set_address(7, reqtype=0x80)  # IN direction, spec: OUT
        self.assertEqual(self.m.addr_pending, 7)
        self.assertEqual(self.m.state, EP0_STATUS_IN)

    def test_wlength_ignored_quirk_q3(self):
        self._set_address(9, wlength=5)
        self.assertEqual(self.m.addr_pending, 9)
        self.assertEqual(self.m.state, EP0_STATUS_IN)

    def test_bus_reset_cancels_pending(self):
        self._set_address(7)
        self.m.bus_reset()
        self.assertEqual(self.m.addr_pending, 0)
        self.assertEqual(self.m.dcfg_addr, 0)
        self.assertEqual(self.m.state, EP0_SETUP)


class TestSetConfiguration(EP0TestCase):
    def _set_config(self, wvalue, reqtype=0x00):
        self.m.receive_setup(make_setup(reqtype, 9, wvalue, 0, 0))

    def test_configure_1_triggers_endpoint_config(self):
        self._set_config(1)
        self.assertEqual(self.m.configured, 1)
        self.assertEqual(self.m.ep_config_log, [
            (PHYS_BULK_OUT, 2, 512, 0),
            (PHYS_BULK_IN, 2, 512, 2),
            (PHYS_NOTIFY_IN, 3, 10, 1)])
        for phys in (PHYS_BULK_OUT, PHYS_BULK_IN, PHYS_NOTIFY_IN):
            self.assertTrue(self.m.dalepena & (1 << phys))
        self.assertEqual(self.m.bulk_out_arms,
                         [(PHYS_BULK_OUT, 512, TRB_NORMAL)])
        self.assertEqual(self.m.state, EP0_STATUS_IN)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_STATUS3, PHYS_EP0_IN, 0))
        self.m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(self.m.state, EP0_SETUP)
        self.assertEqual(self.m.configured, 1)
        self.assertEqual(self.m.dcfg_addr, 0)  # no address side effect

    def test_configure_0_sets_flag_only_quirk_q4(self):
        self._set_config(1)
        self.m.xfer_complete(PHYS_EP0_IN)
        dalepena_before = self.m.dalepena
        configs_before = list(self.m.ep_config_log)
        self._set_config(0)
        self.assertEqual(self.m.configured, 0)
        self.assertEqual(self.m.state, EP0_STATUS_IN)
        # C never disables endpoints / DALEPENA on deconfigure.
        self.assertEqual(self.m.ep_config_log, configs_before)
        self.assertEqual(self.m.dalepena, dalepena_before)
        self.assertEqual(len(self.m.bulk_out_arms), 1)

    def test_wvalue_high_byte_ignored_quirk_q4(self):
        self._set_config(0x0100)  # low byte 0 -> not configured
        self.assertEqual(self.m.configured, 0)
        self.assertEqual(self.m.ep_config_log, [])
        self.setUp()
        self._set_config(0x0101)  # low byte 1 -> configured
        self.assertEqual(self.m.configured, 1)
        self.assertEqual(len(self.m.ep_config_log), 3)

    def test_reconfigure_reruns_endpoint_config_quirk_q4(self):
        self._set_config(1)
        self.m.xfer_complete(PHYS_EP0_IN)
        self._set_config(1)
        self.assertEqual(len(self.m.ep_config_log), 6)
        self.assertEqual(len(self.m.bulk_out_arms), 2)

    def test_wrong_direction_accepted_quirk_q1(self):
        self._set_config(1, reqtype=0x80)  # spec direction is OUT
        self.assertEqual(self.m.configured, 1)
        self.assertEqual(self.m.state, EP0_STATUS_IN)


class TestGetStatus(EP0TestCase):
    def _get_status(self, wlength=2, reqtype=0x80, wvalue=0, windex=0):
        self.m.receive_setup(
            make_setup(reqtype, 0, wvalue, windex, wlength))

    def test_two_zero_bytes(self):
        self._get_status(2)
        self.assertEqual(self.m.state, EP0_DATA_IN)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_DATA, PHYS_EP0_IN, 2))
        self.assertEqual(bytes(self.m.ep0buf[:2]), b"\x00\x00")

    def test_truncation_and_overlong(self):
        for wlen, expect in ((1, 1), (0, 0), (255, 2)):
            with self.subTest(wlength=wlen):
                self.setUp()
                self._get_status(wlen)
                self.assertEqual(self.m.state, EP0_DATA_IN)
                self.assertEqual(self.m.last_ep0_queue,
                                 ("ep0", TRB_DATA, PHYS_EP0_IN, expect))
                self.assertEqual(bytes(self.m.ep0buf[:expect]),
                                 b"\x00" * expect)

    def test_fields_ignored_always_zero_quirk_q5(self):
        self._get_status(2, wvalue=0x1234, windex=0x0082)
        self.assertEqual(bytes(self.m.ep0buf[:2]), b"\x00\x00")
        self.assertEqual(self.m.state, EP0_DATA_IN)

    def test_wrong_direction_stalls(self):
        self._get_status(2, reqtype=0x00)  # OUT for an IN-tail request
        self.assert_stalled_rearmed()

    def test_completion_sequence(self):
        self._get_status(2)
        self.finish_data_in()
        self.assertEqual(self.m.state, EP0_SETUP)


# 9600 8N1: baud LE + stop(0) + parity(0) + databits(8)
LINE_CODING_9600 = struct.pack("<I", 9600) + bytes([0, 0, 8])


class TestLineCoding(EP0TestCase):
    def _get_line_coding(self, wlength=7, reqtype=0xA1, windex=0):
        self.m.receive_setup(make_setup(reqtype, 0x21, 0, windex, wlength))

    def _set_line_coding(self, wlength=7, reqtype=0x21, windex=0):
        self.m.receive_setup(make_setup(reqtype, 0x20, 0, windex, wlength))

    def test_default_is_115200_8n1(self):
        self.assertEqual(DEFAULT_LINE_CODING,
                         b"\x00\xc2\x01\x00\x00\x00\x08")
        self._get_line_coding(7)
        self.assertEqual(self.m.state, EP0_DATA_IN)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_DATA, PHYS_EP0_IN, 7))
        self.assertEqual(bytes(self.m.ep0buf[:7]), DEFAULT_LINE_CODING)

    def test_set_line_coding_store_then_status3(self):
        self._set_line_coding(7)
        self.assertEqual(self.m.state, EP0_DATA_OUT)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_DATA, PHYS_EP0_OUT, 7))
        # Not stored yet: DATA_OUT completion does the memcpy.
        self.assertEqual(bytes(self.m.line_coding), DEFAULT_LINE_CODING)
        self.m.receive_data_out(LINE_CODING_9600)
        self.assertEqual(bytes(self.m.line_coding), LINE_CODING_9600)
        self.assertEqual(self.m.state, EP0_STATUS_IN)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_STATUS3, PHYS_EP0_IN, 0))
        self.m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(self.m.state, EP0_SETUP)

    def test_get_line_coding_returns_stored(self):
        self._set_line_coding(7)
        self.m.receive_data_out(LINE_CODING_9600)
        self.m.xfer_complete(PHYS_EP0_IN)
        self._get_line_coding(7)
        self.assertEqual(bytes(self.m.ep0buf[:7]), LINE_CODING_9600)
        self.finish_data_in()
        self.assertEqual(self.m.state, EP0_SETUP)

    def test_set_wrong_wlength_stalls(self):
        for wlen in (0, 6, 8, 255):
            with self.subTest(wlength=wlen):
                self.setUp()
                self._set_line_coding(wlen)
                self.assert_stalled_rearmed()
                self.assertEqual(bytes(self.m.line_coding),
                                 DEFAULT_LINE_CODING)

    def test_get_truncation_and_overlong(self):
        for wlen, expect in ((4, 4), (0, 0), (255, 7)):
            with self.subTest(wlength=wlen):
                self.setUp()
                self._get_line_coding(wlen)
                self.assertEqual(self.m.last_ep0_queue,
                                 ("ep0", TRB_DATA, PHYS_EP0_IN, expect))
                self.assertEqual(bytes(self.m.ep0buf[:expect]),
                                 DEFAULT_LINE_CODING[:expect])

    def test_wrong_interface_stalls(self):
        # CDC branch gate: (windex & 0xff) == 0, iface 1 is data iface.
        self._set_line_coding(7, windex=1)
        self.assert_stalled_rearmed()
        self.setUp()
        self._get_line_coding(7, windex=1)
        self.assert_stalled_rearmed()

    def test_windex_high_byte_ignored_quirk_q2(self):
        self._get_line_coding(7, windex=0x0100)
        self.assertEqual(self.m.state, EP0_DATA_IN)
        self.assertEqual(bytes(self.m.ep0buf[:7]), DEFAULT_LINE_CODING)

    def test_set_wrong_direction_accepted_quirk_q1(self):
        # IN-direction SET_LINE_CODING: C only checks wlength, then
        # queues the DATA_OUT TRB anyway.
        self._set_line_coding(7, reqtype=0xA1)
        self.assertEqual(self.m.state, EP0_DATA_OUT)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_DATA, PHYS_EP0_OUT, 7))

    def test_get_wrong_direction_stalls(self):
        self._get_line_coding(7, reqtype=0x21)  # OUT, tail enforces IN
        self.assert_stalled_rearmed()

    def test_short_data_out_still_stores_full_7_quirk_q6(self):
        # ep0_complete(DATA_OUT) memcpy()s 7 bytes regardless of the
        # transferred length; a 3-byte host payload leaves the upper
        # ep0buf bytes (stale/zero here) in the stored coding.
        self._set_line_coding(7)
        self.m.receive_data_out(b"\x80\x25\x00")
        self.assertEqual(bytes(self.m.line_coding[:3]), b"\x80\x25\x00")
        self.assertEqual(self.m.state, EP0_STATUS_IN)


class TestSetControlLineState(EP0TestCase):
    def _set_ctrl(self, wvalue, reqtype=0x21, windex=0, wlength=0):
        self.m.receive_setup(
            make_setup(reqtype, 0x22, wvalue, windex, wlength))

    def test_store_and_status3(self):
        self._set_ctrl(0x0003)  # DTR|RTS
        self.assertEqual(self.m.ctrl_line_state, 3)
        self.assertEqual(self.m.state, EP0_STATUS_IN)
        self.assertEqual(self.m.last_ep0_queue,
                         ("ep0", TRB_STATUS3, PHYS_EP0_IN, 0))
        self.m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(self.m.state, EP0_SETUP)
        self.assertEqual(self.m.ctrl_line_state, 3)

    def test_full_wvalue_stored_quirk_q9(self):
        self._set_ctrl(0xFFFF)
        self.assertEqual(self.m.ctrl_line_state, 0xFFFF)

    def test_wrong_direction_and_wlength_ignored_quirk_q1_q9(self):
        self._set_ctrl(0x0001, reqtype=0xA1, wlength=7)
        self.assertEqual(self.m.ctrl_line_state, 1)
        self.assertEqual(self.m.state, EP0_STATUS_IN)

    def test_wrong_interface_stalls(self):
        self._set_ctrl(0x0003, windex=1)
        self.assert_stalled_rearmed()
        self.assertEqual(self.m.ctrl_line_state, 0)


class TestUnknownAndWrongDirection(EP0TestCase):
    def test_unknown_standard_request_stalls_rearms(self):
        self.m.receive_setup(make_setup(0x80, 99, 0, 0, 0))
        self.assert_stalled_rearmed()

    def test_unknown_cdc_request_stalls_rearms(self):
        self.m.receive_setup(make_setup(0xA1, 0x99, 0, 0, 0))
        self.assert_stalled_rearmed()

    def test_vendor_and_reserved_type_stall(self):
        for reqtype in (0xC0, 0xE0, 0x40):  # even with a valid req=6
            with self.subTest(reqtype=hex(reqtype)):
                self.setUp()
                self.m.receive_setup(get_desc_setup(1, reqtype=reqtype,
                                                    wlength=18))
                self.assert_stalled_rearmed()

    def test_wrong_direction_data_tail_requests_stall(self):
        # GET_DESCRIPTOR / GET_STATUS / GET_LINE_CODING all reach the
        # common tail, where !expect_in -> stall (no DATA queued).
        cases = [
            get_desc_setup(1, reqtype=0x00, wlength=18),
            make_setup(0x00, 0, 0, 0, 2),          # GET_STATUS OUT
            make_setup(0x21, 0x21, 0, 0, 7),       # GET_LINE_CODING OUT
        ]
        for pkt in cases:
            with self.subTest(pkt=pkt.hex()):
                self.setUp()
                self.m.receive_setup(pkt)
                self.assert_stalled_rearmed()

    def test_recipient_bits_not_validated_quirk_q2(self):
        # 0x81 = IN + interface recipient for a device-transfer
        # request; C masks only 0x60, so it is accepted as standard.
        self.m.receive_setup(get_desc_setup(1, reqtype=0x81, wlength=18))
        self.assertEqual(self.m.state, EP0_DATA_IN)
        self.setUp()
        # 0xA0 = class IN + device recipient; still hits CDC branch.
        self.m.receive_setup(make_setup(0xA0, 0x21, 0, 0, 7))
        self.assertEqual(self.m.state, EP0_DATA_IN)

    def test_stall_then_valid_request_works(self):
        self.m.receive_setup(make_setup(0x80, 99, 0, 0, 0))
        self.assert_stalled_rearmed()
        self.m.receive_setup(get_desc_setup(1, wlength=18))
        self.assertEqual(self.m.state, EP0_DATA_IN)
        self.assertEqual(bytes(self.m.ep0buf[:18]),
                         DESCS["dwc3_dev_desc"])


class TestCompletionDispatch(EP0TestCase):
    def test_status_in_complete_without_pending_just_rearms(self):
        # SET_CONFIGURATION path: STATUS_IN with addr_pending == 0.
        self.m.receive_setup(make_setup(0x00, 9, 1, 0, 0))
        self.m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(self.m.state, EP0_SETUP)
        self.assertEqual(self.m.dcfg_addr, 0)

    def test_default_complete_rearms_setup(self):
        for state in (EP0_SETUP, EP0_STALL, 99):
            with self.subTest(state=state):
                self.setUp()
                self.m.complete(state)
                self.assertEqual(self.m.state, EP0_SETUP)

    def test_bulk_phys_xfercomplete_ignored_for_ep0(self):
        # poll_events handles phys>1 separately; EP0 setup staged on
        # the ring must not be parsed by a bulk-XFERCOMPLETE event.
        self.m.setup = bytearray(get_desc_setup(1, wlength=18))
        self.m.xfer_complete(PHYS_BULK_OUT)
        self.assertEqual(self.m.state, EP0_SETUP)
        self.assertEqual(self.m.ep0_queues(), [])

    def test_bus_reset_clears_addr_config_keeps_line_coding_q10(self):
        self.m.receive_setup(make_setup(0x21, 0x20, 0, 0, 7))
        self.m.receive_data_out(LINE_CODING_9600)
        self.m.xfer_complete(PHYS_EP0_IN)
        self.m.receive_setup(make_setup(0x00, 5, 4, 0, 0))
        self.m.xfer_complete(PHYS_EP0_IN)
        self.m.receive_setup(make_setup(0x00, 9, 1, 0, 0))
        self.m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual((self.m.dcfg_addr, self.m.configured), (4, 1))
        self.m.bus_reset()
        self.assertEqual(self.m.dcfg_addr, 0)
        self.assertEqual(self.m.configured, 0)
        self.assertEqual(self.m.addr_pending, 0)
        self.assertEqual(bytes(self.m.line_coding), LINE_CODING_9600)
        self.assertEqual(self.m.state, EP0_SETUP)


class TestLiteralEnumerationSequence(EP0TestCase):
    """End-to-end host enumeration against the model, in C order."""

    def test_full_sequence(self):
        m = self.m
        # GET_DESCRIPTOR device (8-byte host probe, then full).
        m.receive_setup(get_desc_setup(1, wlength=8))
        self.assertEqual(bytes(m.ep0buf[:8]), DESCS["dwc3_dev_desc"][:8])
        self.finish_data_in()
        m.receive_setup(get_desc_setup(1, wlength=18))
        self.assertEqual(bytes(m.ep0buf[:18]), DESCS["dwc3_dev_desc"])
        self.finish_data_in()
        # SET_ADDRESS 5 -- deferred until its status completes.
        m.receive_setup(make_setup(0x00, 5, 5, 0, 0))
        self.assertEqual(m.dcfg_addr, 0)
        m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(m.dcfg_addr, 5)
        # Config descriptor + strings.
        m.receive_setup(get_desc_setup(2, wlength=75))
        self.assertEqual(bytes(m.ep0buf[:75]), DESCS["dwc3_cfg_desc"])
        self.finish_data_in()
        m.receive_setup(get_desc_setup(3, 0, wlength=4, windex=0x0409))
        self.assertEqual(bytes(m.ep0buf[:4]), DESCS["dwc3_str_lang"])
        self.finish_data_in()
        # SET_CONFIGURATION 1 -- endpoint config fires.
        m.receive_setup(make_setup(0x00, 9, 1, 0, 0))
        self.assertEqual(len(m.ep_config_log), 3)
        m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(m.state, EP0_SETUP)
        # CDC: SET_LINE_CODING 9600, GET it back, drop DTR/RTS.
        m.receive_setup(make_setup(0x21, 0x20, 0, 0, 7))
        m.receive_data_out(LINE_CODING_9600)
        m.xfer_complete(PHYS_EP0_IN)
        m.receive_setup(make_setup(0xA1, 0x21, 0, 0, 7))
        self.assertEqual(bytes(m.ep0buf[:7]), LINE_CODING_9600)
        self.finish_data_in()
        m.receive_setup(make_setup(0x21, 0x22, 0x0003, 0, 0))
        self.assertEqual(m.ctrl_line_state, 3)
        m.xfer_complete(PHYS_EP0_IN)
        self.assertEqual(m.state, EP0_SETUP)
        self.assertEqual((m.dcfg_addr, m.configured), (5, 1))


if __name__ == "__main__":
    unittest.main(verbosity=2)
