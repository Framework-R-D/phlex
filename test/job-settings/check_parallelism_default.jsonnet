{
  driver: {
    cpp: 'generate_layers',
  },
  sources: {
    parallelism_provider: {
      cpp: 'provide_parallelism',
    },
  },
  modules: {
    verify: {
      cpp: 'check_job_settings',
    },
  },
}
