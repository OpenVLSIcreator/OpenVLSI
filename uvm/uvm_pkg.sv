// Clean-room lightweight IEEE 1800.2-style UVM base class library for Verilator 5.x (--binary --timing).
// Provides uvm_object, uvm_component, phased lifecycle (build->connect->eoe->run->extract->check->report),
// objections, uvm_analysis_port broadcast, config DB, sequences/sequencer/driver/monitor/scoreboard/agent/env/test,
// and structured UVM Report Summary output parsed by flow/uvm_runner.
package uvm_pkg;

  typedef enum int {
    UVM_NONE   = 0,
    UVM_LOW    = 100,
    UVM_MEDIUM = 200,
    UVM_HIGH   = 300
  } uvm_verbosity_e;

  class uvm_report_server;
    static int info_count = 0;
    static int warning_count = 0;
    static int error_count = 0;
    static int fatal_count = 0;
    static int verbosity = UVM_MEDIUM;

    static function void reset();
      info_count = 0;
      warning_count = 0;
      error_count = 0;
      fatal_count = 0;
    endfunction

    static function void info(string id, string msg, int v = UVM_LOW);
      info_count++;
      if (v <= verbosity) $display("UVM_INFO @ %0t [%s] %s", $time, id, msg);
    endfunction

    static function void warning(string id, string msg);
      warning_count++;
      $display("UVM_WARNING @ %0t [%s] %s", $time, id, msg);
    endfunction

    static function void error(string id, string msg);
      error_count++;
      $display("UVM_ERROR @ %0t [%s] %s", $time, id, msg);
    endfunction

    static function void fatal(string id, string msg);
      fatal_count++;
      $display("UVM_FATAL @ %0t [%s] %s", $time, id, msg);
      summarize();
      $fatal(1, msg);
    endfunction

    static function void summarize();
      $display("");
      $display("--- UVM Report Summary ---");
      $display("UVM_INFO : %0d", info_count);
      $display("UVM_WARNING : %0d", warning_count);
      $display("UVM_ERROR : %0d", error_count);
      $display("UVM_FATAL : %0d", fatal_count);
    endfunction
  endclass

  class uvm_config_db;
    static int    int_map[string];
    static string str_map[string];

    static function void set_int(string key, int val);
      int_map[key] = val;
    endfunction

    static function bit get_int(string key, output int val);
      if (int_map.exists(key)) begin
        val = int_map[key];
        return 1'b1;
      end
      val = 0;
      return 1'b0;
    endfunction

    static function void set_str(string key, string val);
      str_map[key] = val;
    endfunction

    static function bit get_str(string key, output string val);
      if (str_map.exists(key)) begin
        val = str_map[key];
        return 1'b1;
      end
      val = "";
      return 1'b0;
    endfunction
  endclass

  class uvm_object;
    string m_name;
    function new(string name = "uvm_object");
      m_name = name;
    endfunction
    virtual function string get_name();
      return m_name;
    endfunction
    virtual function string convert2string();
      return m_name;
    endfunction
  endclass

  class uvm_phase;
    string m_name;
    int m_objections;
    function new(string name = "run");
      m_name = name;
      m_objections = 0;
    endfunction
    function void raise_objection(uvm_object who = null);
      m_objections++;
    endfunction
    function void drop_objection(uvm_object who = null);
      if (m_objections > 0) m_objections--;
    endfunction
    function int get_objection_count();
      return m_objections;
    endfunction
  endclass

  class uvm_sequence_item extends uvm_object;
    function new(string name = "uvm_sequence_item");
      super.new(name);
    endfunction
  endclass

  class uvm_subscriber_base extends uvm_object;
    function new(string name = "uvm_subscriber_base");
      super.new(name);
    endfunction
    virtual function void write_item(uvm_sequence_item item);
    endfunction
  endclass

  class uvm_analysis_port extends uvm_object;
    uvm_subscriber_base subs[$];
    function new(string name = "uvm_analysis_port");
      super.new(name);
    endfunction
    function void connect(uvm_subscriber_base sub);
      subs.push_back(sub);
    endfunction
    function void write(uvm_sequence_item item);
      foreach (subs[i]) subs[i].write_item(item);
    endfunction
  endclass

  class uvm_component extends uvm_object;
    uvm_component m_parent;
    uvm_component m_children[$];
    function new(string name = "uvm_component", uvm_component parent = null);
      super.new(name);
      m_parent = parent;
      if (parent != null) parent.m_children.push_back(this);
    endfunction
    function string get_full_name();
      if (m_parent == null) return m_name;
      return {m_parent.get_full_name(), ".", m_name};
    endfunction
    virtual function void build_phase(uvm_phase phase); endfunction
    virtual function void connect_phase(uvm_phase phase); endfunction
    virtual function void end_of_elaboration_phase(uvm_phase phase); endfunction
    virtual task run_phase(uvm_phase phase); endtask
    virtual function void extract_phase(uvm_phase phase); endfunction
    virtual function void check_phase(uvm_phase phase); endfunction
    virtual function void report_phase(uvm_phase phase); endfunction
  endclass

  class uvm_sequencer extends uvm_component;
    uvm_sequence_item m_queue[$];
    function new(string name = "uvm_sequencer", uvm_component parent = null);
      super.new(name, parent);
    endfunction
    function void put_item(uvm_sequence_item item);
      m_queue.push_back(item);
    endfunction
    function int size();
      return m_queue.size();
    endfunction
    function uvm_sequence_item pop_item();
      if (m_queue.size() == 0) return null;
      return m_queue.pop_front();
    endfunction
  endclass

  class uvm_sequence extends uvm_object;
    uvm_sequencer m_sqr;
    function new(string name = "uvm_sequence");
      super.new(name);
    endfunction
    virtual task body();
    endtask
    task start(uvm_sequencer sqr);
      m_sqr = sqr;
      body();
    endtask
    function void send_item(uvm_sequence_item item);
      if (m_sqr != null) m_sqr.put_item(item);
    endfunction
  endclass

  class uvm_driver extends uvm_component;
    uvm_sequencer seq_item_port;
    function new(string name = "uvm_driver", uvm_component parent = null);
      super.new(name, parent);
    endfunction
  endclass

  class uvm_monitor extends uvm_component;
    uvm_analysis_port ap;
    function new(string name = "uvm_monitor", uvm_component parent = null);
      super.new(name, parent);
      ap = new({name, ".ap"});
    endfunction
  endclass

  class uvm_scoreboard extends uvm_subscriber_base;
    uvm_component m_owner;
    function new(string name = "uvm_scoreboard", uvm_component parent = null);
      super.new(name);
      m_owner = parent;
    endfunction
  endclass

  class uvm_agent extends uvm_component;
    function new(string name = "uvm_agent", uvm_component parent = null);
      super.new(name, parent);
    endfunction
  endclass

  class uvm_env extends uvm_component;
    function new(string name = "uvm_env", uvm_component parent = null);
      super.new(name, parent);
    endfunction
  endclass

  class uvm_test extends uvm_component;
    function new(string name = "uvm_test", uvm_component parent = null);
      super.new(name, parent);
    endfunction
  endclass

  function automatic void uvm_collect(uvm_component root, ref uvm_component list[$]);
    list.push_back(root);
    foreach (root.m_children[i]) uvm_collect(root.m_children[i], list);
  endfunction

  task automatic run_test(uvm_test top);
    uvm_phase ph_build   = new("build");
    uvm_phase ph_connect = new("connect");
    uvm_phase ph_eoe     = new("end_of_elaboration");
    uvm_phase ph_run     = new("run");
    uvm_phase ph_extract = new("extract");
    uvm_phase ph_check   = new("check");
    uvm_phase ph_report  = new("report");
    uvm_component all[$];

    uvm_report_server::reset();
    // Build recursively (new children registered during build_phase are built too)
    begin
      int idx = 0;
      all.push_back(top);
      while (idx < all.size()) begin
        uvm_component c = all[idx];
        c.build_phase(ph_build);
        foreach (c.m_children[i]) all.push_back(c.m_children[i]);
        idx++;
      end
    end
    foreach (all[i]) all[i].connect_phase(ph_connect);
    foreach (all[i]) all[i].end_of_elaboration_phase(ph_eoe);

    // Run phase for top test (which may drive sequences/fork agents)
    top.run_phase(ph_run);

    foreach (all[i]) all[i].extract_phase(ph_extract);
    foreach (all[i]) all[i].check_phase(ph_check);
    foreach (all[i]) all[i].report_phase(ph_report);
    uvm_report_server::summarize();
    if (uvm_report_server::error_count > 0 || uvm_report_server::fatal_count > 0)
      $fatal(1, "UVM test failed");
  endtask

endpackage
