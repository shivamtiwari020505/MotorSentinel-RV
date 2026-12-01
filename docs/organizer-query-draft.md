# Proposal diagram query: draft for the team lead

Status: prepared locally; not sent. Confirm the exact URL submitted in the
portal before sending. The December 1 project plan identifies it as a link
to the diagram on the repository's `main` branch.

To: fpgacontesthelp@microchip.com

Subject: MotorSentinel-RV / Track 2: guidance on preserving proposal diagram link

Dear contest team,

Our selected Track 2 project is MotorSentinel-RV, targeting the PolarFire SoC
Icicle Kit. We would like your guidance on the system diagram linked from
our proposal.

The repository's proposal-stage PDF was committed on September 14, 2026.
During development, the diagram at the same repository path was updated in
October to show implementation progress. The original proposal-stage PDF
is still preserved byte-for-byte in Git history and in the repository's
archive directory.

Original proposal-stage PDF at its immutable commit:
[September 14 diagram](https://github.com/shivamtiwari020505/MotorSentinel-RV/blob/8ef4d72e94bd7b996e61857cca31f4bd1413bf10/docs/MotorSentinel-RV_System_Block_Diagram.pdf).

Development diagram at its immutable commit:
[October 30 diagram](https://github.com/shivamtiwari020505/MotorSentinel-RV/blob/d75473056211ab8c22d23e64f429cf1e845ec319/docs/MotorSentinel-RV_System_Block_Diagram.pdf).

Please advise how you would like the proposal link and these two versions
handled under the rule concerning changes to submitted files. Would you
like us to supply the immutable original link through the portal, or take
another action you authorize?

We are preserving both versions while awaiting your guidance.

Thank you,

MotorSentinel-RV team

## Evidence retained locally

- Original commit: `8ef4d72e94bd7b996e61857cca31f4bd1413bf10`.
- Current diagram's latest content change:
  `d75473056211ab8c22d23e64f429cf1e845ec319`.
- `git rev-parse 8ef4d72:docs/MotorSentinel-RV_System_Block_Diagram.pdf`
  and `git rev-parse HEAD:docs/archive/MotorSentinel-RV_System_Block_Diagram_proposal_v1.pdf`
  both produce Git blob `b0897fb2c0d7de3e4bd882f2d46e72220e47476c`.
- Archived original PDF SHA-256:
  `8b38a240c07bd7cddc2cd51e9a640ade42432068094404b46d371318c4b55d32`.
- Development PDF SHA-256:
  `3353ae553601a061747f8df22b32034b0e43c53f50af2778fe54860ffcdd9db3`.

The [official rules, section 6, page 3](https://ww1.microchip.com/downloads/aemDocuments/documents/FPGA/campaign/PolarFire_FPGA_Design_Contest_2026_Offical_Rules.pdf#page=3)
require authorization for changes to submitted files after the deadline.
The organizer contact is listed in section 1. This draft requests guidance;
it does not presume how the organizers will apply the rule.
