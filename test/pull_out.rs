//! Pulling out after a STOP (`pullOut()` in the remote's src/ossm_ws.cpp),
//! against the firmware's real supervisor, pattern engine and motion
//! controller. `test/run.sh` runs it in a copy of the ossm-rs checkout, as a
//! test of the ossm-m5-remote crate.
//!
//! What matters: from standing still it never moves inward, and it always gets
//! all the way out, whatever pattern was stopped at whatever moment.

use std::cell::RefCell;
use std::pin::pin;
use std::rc::Rc;
use std::task::{Context, Waker};

use embassy_time::{Duration, Instant, MockDriver, Ticker, Timer};
use modes::machine::Machine;
use modes::{Modes, OssmMode, RemoteId, Scope, SupervisorCell, patterns};
use ossm::{MechanicalConfig, MotionChannels, MotionLimits, tracking};
use ossm_m5_remote::handler::{Host, LinkState, handle_packet, next_start};
use ossm_m5_remote::protocol::{M5Command, M5Packet, OSSM_ID, RemoteConfig};
use pattern_engine::{EnginePhase, PatternEngine, PatternEvent, PatternUpdate, pattern_list};
use sim_board::SimBoard;
use sim_motor::SimMotor;

const CONFIG: RemoteConfig = RemoteConfig { max_velocity_mm_s: 600.0, max_travel_mm: 180.0 };

struct Result {
    start: f64,
    high: f64,
    end: f64,
}

/// Plays `pattern` for `run_ms`, stops, waits `gap_ms` and pulls out.
/// `switch`: as the remote does it, or a plain resume.
fn pull_out(pattern: usize, run_ms: u64, gap_ms: u64, torque: bool, switch: bool) -> Result {
    let (receiver, observer, motion) = Box::leak(Box::new(MotionChannels::new())).split();
    let (runner, _, sender) = Box::leak(Box::new(PatternEngine::new())).split();
    let board = SimBoard::new(SimMotor::new(), Box::leak(Box::new(MechanicalConfig::default())));
    let limits = MotionLimits { min_position_mm: 10.0, max_position_mm: 190.0, ..Default::default() };
    let mut controller = receiver.into_controller(board, limits, 0.01);
    tracking::set_enabled(torque);
    let modes = Modes::new().mode(OssmMode::Patterns, patterns).start_in(OssmMode::Patterns);
    let (supervisor, remotes) = Box::leak(Box::new(SupervisorCell::new())).init(modes, sender);
    let scope = Scope::new().sends::<modes::PatternInput>().switches_modes();
    let ossm: &'static _ = Box::leak(Box::new(remotes.handle(RemoteId::M5, scope)));
    let machine: &'static Machine = Box::leak(Box::new(Machine::new()));
    let host: &'static _ = Box::leak(Box::new(Host {
        remote: ossm,
        link: Box::leak(Box::new(LinkState::new(machine))),
        motion: Box::leak(Box::new(observer)),
        config: CONFIG,
    }));
    let mut starts = pin!(async {
        loop {
            next_start(host, || Instant::now().as_millis()).await;
        }
    });
    let mut motor = pin!(async {
        let mut tick = Ticker::every(Duration::from_millis(10));
        loop {
            controller.update().await.unwrap();
            tick.next().await;
        }
    });
    let mut run = pin!(supervisor.run(motion, runner));
    let result = Rc::new(RefCell::new(None));
    let out = result.clone();
    let mut scenario = pin!(async move {
        let m5 = async |command: M5Command, value: f32| {
            let packet = M5Packet { command, value, target: OSSM_ID, ..Default::default() };
            handle_packet(host, &[2, 0, 0, 0, 0, 1], &packet, Instant::now().as_millis()).await;
        };
        m5(M5Command::PatternEngine, pattern as f32).await;
        m5(M5Command::Depth, 150.0).await;
        m5(M5Command::Stroke, 90.0).await;
        m5(M5Command::Speed, 240.0).await;
        m5(M5Command::On, 0.0).await;
        while ossm.status().engine != EnginePhase::Playing(pattern) {
            Timer::after_millis(10).await;
        }
        Timer::after_millis(run_ms).await;
        let mut samples = host.motion.subscribe_samples().unwrap();
        m5(M5Command::Off, 0.0).await;
        Timer::after_millis(gap_ms).await;
        while ossm.status().engine != EnginePhase::Paused(pattern) {
            Timer::after_millis(10).await;
        }
        let mut start = 0.0;
        while let Some(sample) = samples.try_next_message_pure() {
            start = sample.position_mm;
        }

        ossm.send(PatternUpdate::Speed(100.0 / 600.0)).await.unwrap();
        ossm.send(PatternUpdate::Depth(0.0)).await.unwrap();
        ossm.send(PatternUpdate::Stroke(0.0)).await.unwrap();
        if switch {
            tracking::set_enabled(!torque);
        }
        Timer::after_millis(150).await;
        ossm.send(PatternEvent::Resume).await.unwrap();
        Timer::after_millis(100).await;
        tracking::set_enabled(torque);
        let (mut high, mut end) = (start, start);
        for _ in 0..700 {
            Timer::after_millis(10).await;
            while let Some(sample) = samples.try_next_message_pure() {
                high = f64::max(high, sample.position_mm);
                end = sample.position_mm;
            }
        }
        ossm.send(PatternEvent::Pause).await.unwrap();
        Timer::after_millis(300).await;
        assert_eq!(ossm.status().engine, EnginePhase::Paused(pattern));
        *out.borrow_mut() = Some(Result { start, high, end });
    });
    let mut cx = Context::from_waker(Waker::noop());
    for _ in 0..40000 {
        assert!(motor.as_mut().poll(&mut cx).is_pending());
        assert!(run.as_mut().poll(&mut cx).is_pending());
        assert!(starts.as_mut().poll(&mut cx).is_pending());
        if scenario.as_mut().poll(&mut cx).is_ready() {
            return result.borrow_mut().take().unwrap();
        }
        MockDriver::get().advance(Duration::from_millis(1));
    }
    panic!("stalled at {:?}", ossm.status());
}

#[test]
fn never_moves_inward() {
    ossm::background::enable();
    let mut runs = 0;
    for torque in [false, true] {
        for (pattern, meta) in pattern_list().iter().enumerate() {
            for run_ms in [40, 150, 290, 400, 560, 730, 1300, 2900] {
                for gap_ms in [60, 200, 900] {
                    let r = pull_out(pattern, run_ms, gap_ms, torque, true);
                    let name = meta.name;
                    let at = format!("{name}, torque {torque}, {run_ms} ms, {gap_ms} ms: {:.1} {:.1} {:.1}", r.start, r.high, r.end);
                    assert!(r.end < 15.5, "not out: {at}"); // homing leaves 15 mm at the end
                    // With a short gap it may still be braking from the stroke
                    if gap_ms == 900 {
                        assert!(r.high - r.start < 0.05, "moved inward: {at}");
                    }
                    runs += 1;
                }
            }
        }
    }
    println!("{runs} times pulled out");
    // Why Torque is switched: a plain resume first finishes the stroke
    let plain = pull_out(0, 400, 900, false, false);
    assert!(plain.high - plain.start > 30.0, "a plain resume works too now: simplify pullOut()");
}
